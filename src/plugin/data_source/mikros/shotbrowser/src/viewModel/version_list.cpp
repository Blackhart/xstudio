// SPDX-License-Identifier: Apache-2.0
/**
 * @file viewModel/version_list.cpp
 * @brief Version list: page load and the card model.
 */

#include "viewModel/version_list.hpp"

#include "model/dal/dal.hpp"
#include "model/log.hpp"
#include "utility/media.hpp"
#include "utility/thumbnails.hpp"

#include <caf/actor_cast.hpp>
#include <caf/const_typed_message_view.hpp>
#include <caf/detail/behavior_impl.hpp>
#include <caf/make_counted.hpp>
#include <caf/unit.hpp>

#include "xstudio/utility/logging.hpp"

#include <QCoreApplication>
#include <QQmlEngine>
#include <QThread>
#include <QtQml>

#include <chrono>
#include <unordered_set>
#include <utility>

namespace trace = xstudio::mikros_shotbrowser::log;

using namespace xstudio;
using namespace xstudio::mikros_shotbrowser;

namespace xstudio::mikros_shotbrowser {

VersionList *qml_version_list = nullptr; ///< Instance exposed to QML as VersionListBridge.

/**
 * @brief Milliseconds since `started`.
 * @param started Clock reading taken at enter.
 * @return Elapsed milliseconds.
 */
long long elapsedMs(std::chrono::steady_clock::time_point started) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now() - started)
        .count();
}

/**
 * @brief Logs one version-list handler for the scope lifetime.
 */
struct HandlerSpan {
    const char *name = "";            ///< Handler class name.
    const char *catalog = "";         ///< Message catalog.
    std::uint64_t request_id = 0;     ///< Id carried by the message.
    std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();

    /**
     * @brief Logs the handler enter.
     * @param handlerName Handler class name.
     * @param catalogName Message catalog.
     * @param requestId Id carried by the message.
     */
    HandlerSpan(const char *handlerName, const char *catalogName, std::uint64_t requestId)
        : name(handlerName), catalog(catalogName), request_id(requestId) {
        spdlog::info(
            "[mikros] version-list handler enter name={} catalog={} request={}",
            name,
            catalog,
            request_id);
    }

    /** @brief Logs the handler exit and the time spent applying the message. */
    ~HandlerSpan() {
        spdlog::info(
            "[mikros] version-list handler exit name={} catalog={} request={} ms={}",
            name,
            catalog,
            request_id,
            elapsedMs(started));
    }
};

/**
 * @brief Logs a page dropped because a newer version load started.
 * @param where Apply step that noticed the stale id.
 * @param requestId Id on the message.
 * @param current Id the list accepts now.
 */
void logVersionAbort(const char *where, std::uint64_t requestId, std::uint64_t current) {
    spdlog::info(
        "[mikros] version-list abort where={} request={} current={}", where, requestId, current);
}

using CatalogView = caf::const_typed_message_view<
    data_source::put_data_atom,
    std::uint64_t,
    std::string,
    std::int64_t,
    bool,
    std::int64_t,
    bool,
    std::int64_t,
    bool,
    std::int64_t,
    bool,
    std::int64_t,
    bool,
    utility::JsonStore>;

/**
 * @brief Routes a `version` page or `version_count` to `VersionList`.
 *
 * `or_else` tries the next handler only when `invoke` returns false.
 */
class VersionPageHandler : public caf::detail::behavior_impl {
  public:
    /**
     * @brief Stores the list that owns the page and footer update.
     * @param list Version list on the panel actor.
     */
    explicit VersionPageHandler(VersionList *list) : list_(list) {}

    /**
     * @brief Forwards a version page or count, or declines the message.
     * @param visitor Receives an empty result when the page was ours.
     * @param message Worker page.
     * @return False when this handler does not take the message.
     */
    bool invoke(caf::detail::invoke_result_visitor &visitor, caf::message &message) override {
        CatalogView view{message};
        if (!view) {
            return false;
        }
        const std::string &catalog = caf::get<2>(view);
        if (catalog != "version" && catalog != "version_count") {
            return false; ///< Another catalog: the next handler continues.
        }
        const std::uint64_t requestId = caf::get<1>(view);
        [[maybe_unused]] const HandlerSpan span("VersionPageHandler", catalog.c_str(), requestId);
        if (catalog == "version_count") {
            list_->updateVersionFooter(requestId, caf::get<13>(view));
        } else {
            list_->updateVersionList(requestId, caf::get<12>(view), caf::get<13>(view));
        }
        visitor(caf::unit);
        return true;
    }

  private:
    VersionList *list_ = nullptr; ///< Receives version pages and footer counts.
};


/**
 * @brief Routes a `version_thumbs` batch to `VersionList::applyCardImages`.
 *
 * `or_else` tries the next handler only when `invoke` returns false.
 */
class VersionThumbHandler : public caf::detail::behavior_impl {
  public:
    /**
     * @brief Stores the list that owns the cards.
     * @param list Version list on the panel actor.
     */
    explicit VersionThumbHandler(VersionList *list) : list_(list) {}

    /**
     * @brief Applies a thumb batch, or declines the message.
     * @param visitor Receives an empty result when the mail was ours.
     * @param message Thumb batch mail.
     * @return False when this handler does not take the message.
     */
    bool invoke(caf::detail::invoke_result_visitor &visitor, caf::message &message) override {
        CatalogView view{message};
        if (!view) {
            return false;
        }
        if (caf::get<2>(view) != "version_thumbs") {
            return false; ///< Another catalog: the next handler continues.
        }
        [[maybe_unused]] const HandlerSpan span(
            "VersionThumbHandler", "version_thumbs", caf::get<1>(view));
        const std::int64_t projectId = caf::get<3>(view);
        const utility::JsonStore &payload = caf::get<13>(view);
        rememberThumbs(projectId, payload); ///< Playlist can reuse these URLs via thumbFor.
        if (dal::selectedProject() == projectId) {
            list_->applyCardImages(payload);
        }
        visitor(caf::unit);
        return true;
    }

  private:
    VersionList *list_ = nullptr; ///< Receives ready thumb URL batches.
};

/**
 * @brief Routes a `version_transcoded` batch to `VersionList::applyCardTranscoded`.
 *
 * `or_else` tries the next handler only when `invoke` returns false.
 */
class VersionTranscodedHandler : public caf::detail::behavior_impl {
  public:
    /**
     * @brief Stores the list that owns the cards.
     * @param list Version list on the panel actor.
     */
    explicit VersionTranscodedHandler(VersionList *list) : list_(list) {}

    /**
     * @brief Applies a signed-URL batch, or declines the message.
     * @param visitor Receives an empty result when the mail was ours.
     * @param message Transcoded batch mail.
     * @return False when this handler does not take the message.
     */
    bool invoke(caf::detail::invoke_result_visitor &visitor, caf::message &message) override {
        CatalogView view{message};
        if (!view) {
            return false;
        }
        if (caf::get<2>(view) != "version_transcoded") {
            return false; ///< Another catalog: the next handler continues.
        }
        const std::uint64_t requestId = caf::get<1>(view);
        [[maybe_unused]] const HandlerSpan span(
            "VersionTranscodedHandler", "version_transcoded", requestId);
        if (requestId != list_->version_request_id_->load()) {
            logVersionAbort("version-transcoded", requestId, list_->version_request_id_->load());
            visitor(caf::unit);
            return true; ///< clearVersions bumped the id; drop the stale batch.
        }
        const std::int64_t projectId = caf::get<3>(view);
        if (dal::selectedProject() == projectId) {
            list_->applyCardTranscoded(caf::get<13>(view));
        }
        visitor(caf::unit);
        return true;
    }

  private:
    VersionList *list_ = nullptr; ///< Receives ready signed-URL batches.
};

// ---------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------

namespace {

/**
 * @brief Turns one field style into the object QML looks up.
 * @param style Colours, labels, and the fallback colour.
 * @return `{colors, labels, defaultColor}`.
 */
nlohmann::json styleJson(const dal::StatusStyle &style) {
    nlohmann::json colors = nlohmann::json::object();
    for (const auto &entry : style.colors) {
        colors[entry.first] = entry.second; ///< One ShotGrid code.
    }
    nlohmann::json labels = nlohmann::json::object();
    for (const auto &entry : style.labels) {
        labels[entry.first] = entry.second;
    }
    return nlohmann::json{
        {"colors", std::move(colors)},
        {"labels", std::move(labels)},
        {"defaultColor", style.defaultColor}};
}

/**
 * @brief Status styles the version cards show.
 * @return `version.status` and `version.artistic_status` only.
 */
nlohmann::json versionStatusStyles() {
    nlohmann::json version = nlohmann::json::object();
    version["status"] = styleJson(dal::statusStyle("version", "status"));
    version["artistic_status"] = styleJson(dal::statusStyle("version", "artistic_status"));
    nlohmann::json styles = nlohmann::json::object();
    styles["version"] = std::move(version);
    return styles;
}

} // namespace

VersionList::VersionList(plugin::StandardPlugin &panel)
    : QObject(nullptr), panel_(panel), cards_(this) {
    adoptUiThread(); ///< The view and the model share the application thread.
    initQmlAttributes(panel);
    registerQmlSingleton();
}

void VersionList::adoptUiThread() {
    QCoreApplication *app = QCoreApplication::instance();
    if (app == nullptr || thread() == app->thread()) {
        return; ///< Already on the UI thread, or the application is not up yet.
    }
    moveToThread(app->thread()); ///< Children, including `cards_`, follow this object.
    if (thread() != app->thread()) {
        // trace::error("version list stayed off the UI thread"); ///< The view would count inserted rows twice.
    }
}

bool VersionList::deferToUi(std::function<void()> action) {
    if (QThread::currentThread() == thread()) {
        return false; ///< This call already runs where the ListView listens.
    }
    QMetaObject::invokeMethod(this, std::move(action), Qt::QueuedConnection);
    return true; ///< The UI thread applies the change, then the view updates inside it.
}

QAbstractListModel *VersionList::cards() { return &cards_; }

void VersionList::registerQmlSingleton() {
    qml_version_list = this;
    static bool registered = false;
    if (registered) {
        return;
    }
    registered = true;
    // Separate URI so VersionList.qml (in MikrosShotBrowser) does not import its own module.
    qmlRegisterSingletonType<VersionList>(
        "mikros.shotbrowser.versions",
        1,
        0,
        "VersionListBridge",
        [](QQmlEngine *engine, QJSEngine *) -> QObject * {
            Q_ASSERT(qml_version_list != nullptr);
            engine->setObjectOwnership(qml_version_list, QQmlEngine::CppOwnership);
            return qml_version_list;
        });
}

void VersionList::initQmlAttributes(plugin::StandardPlugin &panel) {
    footer_ = panel.add_string_attribute("VersionListFooter", "VersionListFooter", "");
    footer_->expose_in_ui_attrs_group("mikros_shotbrowser_attributes");
    versions_loaded_ = panel.add_boolean_attribute("VersionsLoaded", "VersionsLoaded", false);
    versions_loaded_->expose_in_ui_attrs_group("mikros_shotbrowser_attributes");
    load_more_versions_ =
        panel.add_string_attribute("LoadMoreVersions", "LoadMoreVersions", "");
    load_more_versions_->expose_in_ui_attrs_group("mikros_shotbrowser_attributes");
    version_search_ = panel.add_string_attribute("VersionSearch", "VersionSearch", "");
    version_search_->expose_in_ui_attrs_group("mikros_shotbrowser_attributes");
    open_version_ = panel.add_string_attribute("OpenVersion", "OpenVersion", "");
    open_version_->expose_in_ui_attrs_group("mikros_shotbrowser_attributes");
    preview_version_ = panel.add_string_attribute("PreviewVersion", "PreviewVersion", "");
    preview_version_->expose_in_ui_attrs_group("mikros_shotbrowser_attributes");
    module::JsonAttribute *status_styles = panel.add_json_attribute(
        "StatusStyles", "StatusStyles", versionStatusStyles()); ///< Fixed for the process.
    status_styles->expose_in_ui_attrs_group("mikros_shotbrowser_attributes");
}

std::optional<std::string> VersionList::activeSearchQuery() const {
    if (search_query_.empty()) {
        return std::nullopt;
    }
    return search_query_;
}

// ---------------------------------------------------------------------------
// Version list. The panel clears first; unknown rows become cards and publish JSON.
// ---------------------------------------------------------------------------

namespace {

/**
 * @brief Shelf version Where, combined with the tree scope.
 * @return The version FieldExpr, or null when no shelf is active or it has no version terms.
 */
std::shared_ptr<const pms::ExprNode> versionShelfWhere() {
    if (!dal::hasActiveShelf()) {
        return nullptr; ///< No shelf: the tree scope is enough.
    }
    return dal::activeShelfFilter("version"); ///< No version terms → null.
}

} // namespace

void VersionList::loadVersionsAsync(const char *cause) {
    if (dal::selectedProject() == -1) {
        spdlog::info("[mikros] version-list load skip cause={} reason=no-project", cause);
        return; ///< No project: leave whatever clearVersions already emptied.
    }
    const auto started = std::chrono::steady_clock::now();
    next_cursor_.reset(); ///< A new first page replaces any pending continuation.
    more_incoming_ = false;
    const std::uint64_t requestId = ++(*version_request_id_); ///< Stop the version fetch already running.
    const std::int64_t projectId = dal::selectedProject();
    const VersionParents parents = readVersionParents();
    spdlog::info(
        "[mikros] version-list load enter cause={} request={} project={} sequence={} shot={} asset={}",
        cause,
        requestId,
        projectId,
        parents.sequenceId.value_or(-1),
        parents.shotId.value_or(-1),
        parents.assetId.value_or(-1));
    const std::optional<std::string> nameOrId = activeSearchQuery();
    const std::shared_ptr<const pms::ExprNode> where = versionShelfWhere();
    CatalogLoadRequest request = makeCatalogRequest(
        &panel_, CatalogKind::Version, requestId, projectId);
    request.sequence = parents.sequenceId;
    request.shot = parents.shotId;
    request.asset = parents.assetId;
    request.name_or_id = nameOrId;
    request.where = where;
    request.sort = dal::versionSort(); ///< Captured with the page so a later menu change does not rewrite it.
    request.generation = version_request_id_; ///< The worker stops before the next find when this moves.
    launchCatalogLoad(panel_.system(), std::move(request));
    CatalogLoadRequest counts =
        makeCatalogRequest(&panel_, CatalogKind::VersionCount, requestId, projectId);
    counts.sequence = parents.sequenceId;
    counts.shot = parents.shotId;
    counts.asset = parents.assetId;
    counts.name_or_id = nameOrId;
    counts.where = where;
    counts.generation = version_request_id_; ///< Drop a stale footer with the pages.
    launchCatalogLoad(panel_.system(), std::move(counts));
    spdlog::info(
        "[mikros] version-list load exit cause={} request={} ms={}",
        cause,
        requestId,
        elapsedMs(started));
}

void VersionList::loadVersionsFromNameOrIdAsync(const std::string &text) {
    // Empty text clears the filter and reloads.
    // trace::info("ui search versions text=" + trace::quoted(text));
    search_query_ = text; ///< Empty clears the filter; the DAL trims before Where.
    loadVersionsAsync("search");
}

void VersionList::loadMoreVersionsAsync() {
    if (dal::selectedProject() == -1 || !next_cursor_ || more_incoming_) {
        return; ///< Nothing left to fetch, or a more-page is already on the way.
    }
    // trace::info("ui scroll versions"); ///< The next version page follows this line.
    const auto started = std::chrono::steady_clock::now();
    more_incoming_ = true;
    const std::uint64_t requestId = version_request_id_->load(); ///< Same generation as the first page.
    spdlog::info("[mikros] version-list load enter cause=scroll request={}", requestId);
    const std::int64_t projectId = dal::selectedProject();
    const VersionParents parents = readVersionParents();
    CatalogLoadRequest request =
        makeCatalogRequest(&panel_, CatalogKind::Version, requestId, projectId);
    request.sequence = parents.sequenceId;
    request.shot = parents.shotId;
    request.asset = parents.assetId;
    request.cursor = next_cursor_;
    request.name_or_id = activeSearchQuery();
    request.where = versionShelfWhere();
    request.sort = dal::versionSort(); ///< Same order as the pages already on screen.
    request.generation = version_request_id_; ///< Drop the page when clearVersions moves the id.
    launchCatalogLoad(panel_.system(), std::move(request));
    spdlog::info(
        "[mikros] version-list load exit cause=scroll request={} ms={}",
        requestId,
        elapsedMs(started));
}

void VersionList::clearVersions() {
    ++(*version_request_id_); ///< Drop pages that still belong to the previous selection.
    next_cursor_.reset();
    more_incoming_ = false;
    clearFooterValue(); ///< Clear until the next count arrives.
    clearVersionsLoadedFlag();
    removeVersionCards();
}

void VersionList::removeVersionCards() {
    if (deferToUi([this]() { removeVersionCards(); })) {
        return; ///< The ListView drops its rows on the UI thread.
    }
    cards_.beginReset(); ///< The view drops every row before the vector is empty.
    versions_.clear();
    cards_.endReset();
}

namespace {

/**
 * @brief Formats the version-list footer as loaded cards over the server total.
 * @param loaded Cards currently held by the list.
 * @param total Match count from the server, or -1 when the count has not arrived.
 * @return Footer text for debug (`N / T versions`), or `No versions` when total is zero.
 */
std::string formatVersionFooter(std::size_t loaded, int total) {
    if (total == 0) {
        return "No versions";
    }
    if (total < 0) {
        return std::to_string(loaded) + " loaded";
    }
    return std::to_string(loaded) + " / " + std::to_string(total) + " versions";
}

} // namespace

void VersionList::updateVersionFooter(
    std::uint64_t requestId, const utility::JsonStore &payload) {
    if (requestId != version_request_id_->load()) {
        logVersionAbort("version-footer", requestId, version_request_id_->load());
        return;
    }
    version_total_ = payload.value("versions", 0);
    refreshFooterValue();
}

void VersionList::refreshFooterValue() {
    if (!footer_) {
        return;
    }
    footer_->set_value(formatVersionFooter(versions_.size(), version_total_));
}

void VersionList::clearFooterValue() {
    version_total_ = -1;
    if (footer_) {
        footer_->set_value("");
    }
}

void VersionList::clearVersionsLoadedFlag() {
    if (versions_loaded_) {
        versions_loaded_->set_value(false); ///< An empty list is a load in progress, not a result.
    }
}

void VersionList::updateVersionList(
    std::uint64_t requestId, bool /*append*/, const utility::JsonStore &payload) {
    if (requestId != version_request_id_->load()) {
        logVersionAbort("version-page", requestId, version_request_id_->load());
        return;
    }
    if (payload.contains("next_cursor") && payload.at("next_cursor").is_string()) {
        next_cursor_ = payload.at("next_cursor").get<std::string>();
    } else {
        next_cursor_.reset(); ///< Last page, or a payload without a continuation.
    }
    more_incoming_ = false; ///< This page arrived; another more-request may start.
    const utility::JsonStore rowsJson =
        payload.contains("rows") ? utility::JsonStore(payload.at("rows")) : payload;
    const std::vector<poco::VersionListElement> rows =
        rowsFromJson<poco::VersionListElement>(rowsJson);
    addVersionCards(rows, requestId);
    const std::int64_t projectId = dal::selectedProject();
    std::vector<std::int64_t> versionIds;
    versionIds.reserve(rows.size());
    for (const poco::VersionListElement &row : rows) {
        versionIds.push_back(row.id);
    }
    scheduleVersionThumbs(projectId, std::move(versionIds)); ///< Thumbs do not wait for the insert.
    scheduleVersionTranscoded(projectId, rows);
}

void VersionList::addVersionCards(
    std::vector<poco::VersionListElement> rows, std::uint64_t requestId) {
    if (deferToUi([this, rows, requestId]() { addVersionCards(rows, requestId); })) {
        return; ///< The ListView inserts these cards on the UI thread.
    }
    if (requestId != version_request_id_->load()) {
        logVersionAbort("version-cards", requestId, version_request_id_->load());
        return;
    }
    const std::vector<poco::VersionListElement> newRows = findUnknownVersionRows(rows);
    if (!newRows.empty()) {
        const int first = static_cast<int>(versions_.size());
        const int last = first + static_cast<int>(newRows.size()) - 1;
        cards_.beginInsert(first, last); ///< Announce the page before the cards exist.
        versions_.reserve(versions_.size() + newRows.size());
        for (const poco::VersionListElement &row : newRows) {
            versions_.push_back(std::make_unique<VersionCard>(row, row.name));
        }
        cards_.endInsert();
    }
    refreshFooterValue(); ///< Show how many cards are loaded versus the server total.
    markVersionsLoaded();
}

void VersionList::updateVersionCards(
    std::vector<std::pair<std::int64_t, std::string>> changes, VersionCardField field) {
    if (deferToUi([this, changes, field]() { updateVersionCards(changes, field); })) {
        return; ///< The ListView reads the new field on the UI thread.
    }
    for (const auto &[id, value] : changes) {
        if (value.empty()) {
            continue;
        }
        const int row = findCardRow(id);
        if (row < 0) {
            continue; ///< The card left the list before this update.
        }
        if (field == VersionCardField::Image) {
            versions_[static_cast<std::size_t>(row)]->setImage(value);
            cards_.notifyImage(row); ///< The card redraws this image without rebuilding the list.
            continue;
        }
        poco::VersionTranscodedMedia media;
        media.id = id;
        media.uploaded_movie = value;
        versions_[static_cast<std::size_t>(row)]->setTranscoded(media);
        cards_.notifyUploadedMovie(row); ///< The card keeps this URL for the next open.
    }
}

std::vector<poco::VersionListElement> VersionList::findUnknownVersionRows(
    const std::vector<poco::VersionListElement> &rows) const {
    std::unordered_set<std::int64_t> knownIds;
    knownIds.reserve(versions_.size());
    for (const std::unique_ptr<VersionCard> &card : versions_) {
        knownIds.insert(card->id());
    }
    std::vector<poco::VersionListElement> newRows;
    newRows.reserve(rows.size());
    for (const poco::VersionListElement &row : rows) {
        if (knownIds.insert(row.id).second) {
            newRows.push_back(row); ///< Skip a version already stored as a card.
        }
    }
    return newRows;
}

VersionCard *VersionList::findCard(std::int64_t versionId) const {
    for (const std::unique_ptr<VersionCard> &card : versions_) {
        if (card->id() == versionId) {
            return card.get();
        }
    }
    return nullptr;
}

int VersionList::findCardRow(std::int64_t versionId) const {
    for (std::size_t index = 0; index < versions_.size(); ++index) {
        if (versions_[index]->id() == versionId) {
            return static_cast<int>(index);
        }
    }
    return -1;
}

void VersionList::scheduleVersionThumbs(
    std::int64_t projectId, std::vector<std::int64_t> versionIds) {
    if (projectId == -1 || versionIds.empty()) {
        return;
    }
    const caf::weak_actor_ptr panel = caf::actor_cast<caf::weak_actor_ptr>(&panel_);
    scheduleThumbs(
        projectId,
        std::move(versionIds),
        [panel, projectId](std::vector<std::pair<std::int64_t, std::string>> ready) {
            if (ready.empty()) {
                return;
            }
            nlohmann::json body = nlohmann::json::array();
            for (auto &[id, fileUrl] : ready) {
                body.push_back({{"versionId", id}, {"image", std::move(fileUrl)}});
            }
            sendCatalog(
                panel,
                0,
                "version_thumbs",
                projectId,
                {},
                false,
                utility::JsonStore(std::move(body)));
        });
}

void VersionList::scheduleVersionTranscoded(
    std::int64_t projectId, const std::vector<poco::VersionListElement> &rows) {
    if (projectId == -1 || rows.empty()) {
        return;
    }
    const caf::weak_actor_ptr panel = caf::actor_cast<caf::weak_actor_ptr>(&panel_);
    const std::uint64_t requestId = version_request_id_->load();
    scheduleVersionTranscodedResolve(
        projectId,
        rows,
        [panel, projectId, requestId](std::vector<poco::VersionTranscodedMedia> ready) {
            if (ready.empty()) {
                return;
            }
            nlohmann::json body = nlohmann::json::array();
            for (poco::VersionTranscodedMedia &row : ready) {
                body.push_back(
                    {{"versionId", row.id},
                     {"uploadedMovie", std::move(row.uploaded_movie)}});
            }
            sendCatalog(
                panel,
                requestId,
                "version_transcoded",
                projectId,
                {},
                false,
                utility::JsonStore(std::move(body)));
        });
}

void VersionList::applyCardImages(const utility::JsonStore &payload) {
    if (!payload.is_array() || payload.empty()) {
        return;
    }
    std::vector<std::pair<std::int64_t, std::string>> changes;
    for (const auto &entry : payload) {
        if (!entry.contains("versionId") || !entry.contains("image")) {
            continue;
        }
        const std::string image = entry["image"].get<std::string>();
        if (image.empty()) {
            continue;
        }
        changes.emplace_back(entry["versionId"].get<std::int64_t>(), image);
    }
    updateVersionCards(std::move(changes), VersionCardField::Image);
}

void VersionList::applyCardTranscoded(const utility::JsonStore &payload) {
    if (!payload.is_array() || payload.empty()) {
        return;
    }
    std::vector<std::pair<std::int64_t, std::string>> changes;
    for (const auto &entry : payload) {
        if (!entry.contains("versionId") || !entry.contains("uploadedMovie")) {
            continue;
        }
        const std::string uploaded = entry["uploadedMovie"].get<std::string>();
        if (uploaded.empty()) {
            continue;
        }
        changes.emplace_back(entry["versionId"].get<std::int64_t>(), uploaded);
    }
    updateVersionCards(std::move(changes), VersionCardField::UploadedMovie);
}

void VersionList::markVersionsLoaded() {
    if (versions_loaded_) {
        versions_loaded_->set_value(true); ///< Zero rows is still a finished load.
    }
}

// ---------------------------------------------------------------------------
// Pages. The worker mail is accepted here, then handed to the list.
// ---------------------------------------------------------------------------

caf::message_handler VersionList::message_handler_extensions() {
    caf::detail::behavior_impl::pointer pages = caf::make_counted<VersionPageHandler>(this);
    caf::detail::behavior_impl::pointer thumbs = caf::make_counted<VersionThumbHandler>(this);
    caf::detail::behavior_impl::pointer transcoded =
        caf::make_counted<VersionTranscodedHandler>(this);
    return caf::message_handler{std::move(pages)}
        .or_else(caf::message_handler{std::move(thumbs)})
        .or_else(caf::message_handler{std::move(transcoded)});
}

void VersionList::open_version(const std::string &text) {
    if (text.empty()) {
        return;
    }
    nlohmann::json body;
    try {
        body = nlohmann::json::parse(text);
    } catch (const std::exception &) {
        // log::error("open_version request is not json");
        return;
    }
    if (!body.is_object()) {
        return;
    }
    const std::int64_t versionId = body.value("versionId", std::int64_t{0});
    // trace::info(
        // "ui open version id=" + std::to_string(versionId) + " name=" +
        // trace::quoted(body.value("name", std::string()))); ///< Open loads paths when missing.
    const std::int64_t projectId =
        dal::selectedProject() == -1 ? std::int64_t{0} : dal::selectedProject();
    std::string frameRange = body.value("frameRange", std::string());
    std::string frames;
    std::string movie;
    std::string uploadedMovie;
    bool pathsKnown = false;
    if (const VersionCard *card = findCard(versionId)) {
        if (frameRange.empty()) {
            frameRange = card->frameRange();
        }
        frames = card->frames();
        movie = card->movie();
        uploadedMovie = card->uploadedMovie();
        pathsKnown = true; ///< Card already carries list paths (possibly empty).
    }
    mikros_shotbrowser::openVersion(
        panel_,
        utility::JsonStore(
            {{"versionId", versionId},
             {"projectId", projectId},
             {"name", body.value("name", std::string())},
             {"playlistName", body.value("playlistName", std::string())},
             {"frameRange", frameRange},
             {"frames", frames},
             {"movie", movie},
             {"uploadedMovie", uploadedMovie},
             {"pathsKnown", pathsKnown}}));
}

void VersionList::preview_version(const std::string &text) {
    if (text.empty()) {
        return;
    }
    nlohmann::json body;
    try {
        body = nlohmann::json::parse(text);
    } catch (const std::exception &) {
        // log::error("preview_version request is not json");
        return;
    }
    if (!body.is_object()) {
        return;
    }
    const std::int64_t versionId = body.value("versionId", std::int64_t{0});
    // trace::info(
        // "ui preview version id=" + std::to_string(versionId) + " name=" +
        // trace::quoted(body.value("name", std::string()))); ///< Preview loads one version.
    const std::int64_t projectId =
        dal::selectedProject() == -1 ? std::int64_t{0} : dal::selectedProject();
    std::string frameRange = body.value("frameRange", std::string());
    std::string frames;
    std::string movie;
    std::string uploadedMovie;
    bool pathsKnown = false;
    if (const VersionCard *card = findCard(versionId)) {
        if (frameRange.empty()) {
            frameRange = card->frameRange();
        }
        frames = card->frames();
        movie = card->movie();
        uploadedMovie = card->uploadedMovie();
        pathsKnown = true; ///< Card already carries list paths (possibly empty).
    }
    mikros_shotbrowser::previewVersion(
        panel_,
        utility::JsonStore(
            {{"versionId", versionId},
             {"projectId", projectId},
             {"name", body.value("name", std::string())},
             {"frameRange", frameRange},
             {"frames", frames},
             {"movie", movie},
             {"uploadedMovie", uploadedMovie},
             {"pathsKnown", pathsKnown}}));
}

void VersionList::attribute_changed(const utility::Uuid &attr_uuid, int role) {
    if (role == module::Attribute::Value && open_version_ && attr_uuid == open_version_->uuid()) {
        open_version(open_version_->value()); ///< This write only. The following JSON must not replay it.
        return;
    }
    if (role == module::Attribute::Value && preview_version_ &&
        attr_uuid == preview_version_->uuid()) {
        preview_version(preview_version_->value()); ///< This write only. The following JSON must not replay it.
        return;
    }
    if (role != module::Attribute::Value) {
        return;
    }
    if (load_more_versions_ && attr_uuid == load_more_versions_->uuid()) {
        loadMoreVersionsAsync(); ///< QML bumped the attribute near the bottom of the list.
        return;
    }
    if (version_search_ && attr_uuid == version_search_->uuid()) {
        clearVersions(); ///< Drop the previous filter result before the new first page.
        loadVersionsFromNameOrIdAsync(version_search_->value());
    }
}

} // namespace xstudio::mikros_shotbrowser
