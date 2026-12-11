// SPDX-License-Identifier: Apache-2.0
/**
 * @file viewModel/playlist_tree.cpp
 * @brief Playlist tree: paged names, unfolded versions, footer, and thumbnail stamp.
 */

#include "viewModel/playlist_tree.hpp"
#include "viewModel/playlist_card.hpp"
#include "utility/media.hpp"
#include "utility/thumbnails.hpp"

#include <caf/actor_cast.hpp>
#include <caf/const_typed_message_view.hpp>
#include <caf/detail/behavior_impl.hpp>
#include <caf/make_counted.hpp>
#include <caf/unit.hpp>

#include <QCollator>
#include <QCoreApplication>
#include <QQmlEngine>
#include <QString>
#include <QThread>
#include <QtQml>

#include <algorithm>
#include <functional>
#include <iterator>
#include <utility>

namespace trace = xstudio::mikros_shotbrowser::log;

using namespace xstudio;
using namespace xstudio::mikros_shotbrowser;

namespace xstudio::mikros_shotbrowser {

PlaylistTree *qml_playlist_tree = nullptr; ///< Instance exposed to QML as PlaylistTreeBridge.

namespace {

using PlaylistPage = std::function<void(
    std::uint64_t,
    const std::string &,
    std::int64_t,
    bool,
    std::int64_t,
    const utility::JsonStore &)>;

/**
 * @brief Applies a playlist page and declines every other catalog.
 *
 * `or_else` tries the next handler only when `invoke` returns false.
 */
class PlaylistPageHandler : public caf::detail::behavior_impl {
  public:
    /**
     * @brief Stores the lambda that applies one playlist page.
     * @param apply Called on the panel actor for a current playlist page.
     */
    explicit PlaylistPageHandler(PlaylistPage apply) : apply_(std::move(apply)) {}

    /**
     * @brief Runs the playlist lambda, or declines the message.
     * @param visitor Receives an empty result when the page was ours.
     * @param message Worker page.
     * @return False when this handler does not take the message.
     */
    bool invoke(caf::detail::invoke_result_visitor &visitor, caf::message &message) override {
        using view_type = caf::const_typed_message_view<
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
        view_type view{message};
        if (!view) {
            return false;
        }
        const std::string catalog = caf::get<2>(view);
        if (catalog != "playlist_tree" && catalog != "playlist_count" &&
            catalog != "playlist_versions" && catalog != "playlist_version_thumbs" &&
            catalog != "playlist_version_transcoded") {
            return false; ///< Another catalog: the next handler continues.
        }
        apply_(
            caf::get<1>(view),
            catalog,
            caf::get<3>(view),
            caf::get<12>(view),
            caf::get<11>(view),
            caf::get<13>(view));
        visitor(caf::unit);
        return true;
    }

  private:
    PlaylistPage apply_; ///< Lambda stored by `message_handler_extensions`.
};

/**
 * @brief Formats the playlist-tree footer as loaded names over the server total.
 * @param loaded Playlist nodes currently held by the tree.
 * @param total Match count from the server, or -1 when the count has not arrived.
 * @return Footer text for debug (`N / T playlists`), or `No playlists` when total is zero.
 */
std::string formatPlaylistFooter(std::size_t loaded, int total) {
    if (total == 0) {
        return "No playlists";
    }
    if (total < 0) {
        return std::to_string(loaded) + " loaded";
    }
    return std::to_string(loaded) + " / " + std::to_string(total) + " playlists";
}

} // namespace

// ---------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------

PlaylistTree::PlaylistTree(plugin::StandardPlugin &panel)
    : QObject(nullptr), panel_(panel), rows_(this) {
    adoptUiThread(); ///< The view and the model share the application thread.
    initQmlAttributes(panel);
    registerQmlSingleton();
}

void PlaylistTree::adoptUiThread() {
    QCoreApplication *app = QCoreApplication::instance();
    if (app == nullptr || thread() == app->thread()) {
        return; ///< Already on the UI thread, or the application is not up yet.
    }
    moveToThread(app->thread()); ///< Children, including `rows_`, follow this object.
    if (thread() != app->thread()) {
        trace::report("playlist_tree", "", "stayed off the UI thread"); ///< The view would copy indexes too late.
    }
}

bool PlaylistTree::deferToUi(std::function<void()> action) {
    if (QThread::currentThread() == thread()) {
        return false; ///< This call already runs where the TreeView listens.
    }
    QMetaObject::invokeMethod(this, std::move(action), Qt::QueuedConnection);
    return true; ///< The UI thread applies the change, then the view updates inside it.
}

QAbstractItemModel *PlaylistTree::rows() { return &rows_; }

void PlaylistTree::registerQmlSingleton() {
    qml_playlist_tree = this;
    static bool registered = false;
    if (registered) {
        return;
    }
    registered = true;
    // Separate URI so PlaylistTree.qml (in MikrosShotBrowser) does not import its own module.
    qmlRegisterSingletonType<PlaylistTree>(
        "mikros.shotbrowser.playlists",
        1,
        0,
        "PlaylistTreeBridge",
        [](QQmlEngine *engine, QJSEngine *) -> QObject * {
            Q_ASSERT(qml_playlist_tree != nullptr);
            engine->setObjectOwnership(qml_playlist_tree, QQmlEngine::CppOwnership);
            return qml_playlist_tree;
        });
}

void PlaylistTree::initQmlAttributes(plugin::StandardPlugin &panel) {
    expanded_ = panel.add_string_attribute("ExpandedPlaylist", "ExpandedPlaylist", "");
    expanded_->expose_in_ui_attrs_group("mikros_shotbrowser_attributes");
    playlists_loaded_ = panel.add_boolean_attribute("PlaylistsLoaded", "PlaylistsLoaded", false);
    playlists_loaded_->expose_in_ui_attrs_group("mikros_shotbrowser_attributes");
    load_more_playlists_ =
        panel.add_string_attribute("LoadMorePlaylists", "LoadMorePlaylists", "");
    load_more_playlists_->expose_in_ui_attrs_group("mikros_shotbrowser_attributes");
    playlist_search_ = panel.add_string_attribute("PlaylistSearch", "PlaylistSearch", "");
    playlist_search_->expose_in_ui_attrs_group("mikros_shotbrowser_attributes");
    footer_ = panel.add_string_attribute("PlaylistTreeFooter", "PlaylistTreeFooter", "");
    footer_->expose_in_ui_attrs_group("mikros_shotbrowser_attributes");
    open_playlist_ = panel.add_string_attribute("OpenPlaylist", "OpenPlaylist", "");
    open_playlist_->expose_in_ui_attrs_group("mikros_shotbrowser_attributes");
}

std::optional<std::string> PlaylistTree::activeSearchQuery() const {
    if (search_query_.empty()) {
        return std::nullopt;
    }
    return search_query_;
}

// ---------------------------------------------------------------------------
// Unfold. A name loads that playlist's versions. Selecting nothing else does.
// ---------------------------------------------------------------------------

void PlaylistTree::attribute_changed(const utility::Uuid &attr_uuid, int role) {
    if (role == module::Attribute::Value && open_playlist_ &&
        attr_uuid == open_playlist_->uuid()) {
        open_playlist(open_playlist_->value()); ///< This write only. The following JSON must not replay it.
        return;
    }
    if (role != module::Attribute::Value) {
        return;
    }
    if (load_more_playlists_ && attr_uuid == load_more_playlists_->uuid()) {
        loadMorePlaylistsAsync(); ///< QML bumped the attribute near the bottom of the list.
        return;
    }
    if (playlist_search_ && attr_uuid == playlist_search_->uuid()) {
        clearPlaylists(); ///< Drop the previous filter result before the new first page.
        loadPlaylistsFromNameOrIdAsync(playlist_search_->value());
        return;
    }
    if (!expanded_ || attr_uuid != expanded_->uuid()) {
        return; ///< Only an unfold loads versions.
    }
    expandPlaylist();
}

void PlaylistTree::open_playlist(const std::string &text) {
    if (text.empty()) {
        return;
    }
    nlohmann::json body;
    try {
        body = nlohmann::json::parse(text);
    } catch (const std::exception &) {
        log::report("open_playlist", "json", "request is not json");
        return;
    }
    if (!body.is_object()) {
        return;
    }
    const std::int64_t playlistId = body.value("playlistId", std::int64_t{0});
    const std::string name = body.value("name", std::string());
    trace::info(
        "ui open catalog=playlist id=" + std::to_string(playlistId) + " name=" +
        trace::quoted(name)); ///< Open loads the playlist versions into the viewer.
    const std::int64_t projectId =
        dal::selectedProject() == -1 ? std::int64_t{0} : dal::selectedProject();
    mikros_shotbrowser::openPlaylist(panel_, playlistId, projectId, name);
}

void PlaylistTree::expandPlaylist() {
    const std::string name = expanded_->value();
    if (name.empty() || dal::selectedProject() == -1) {
        return; ///< Closing the branch loads nothing.
    }
    const int index = findPlaylistIndexByName(name);
    if (index < 0) {
        return;
    }
    const std::int64_t playlistId = nodes_[static_cast<std::size_t>(index)].header.id();
    if (!versionsReady(playlistId)) {
        trace::info(
            "ui unfold catalog=playlist id=" + std::to_string(playlistId) + " name=" +
            trace::quoted(name)); ///< Unfold loads this playlist's versions.
        loadVersionsForPlaylistAsync(playlistId, "unfold"); ///< Unfold loads versions.
    }
}

void PlaylistTree::clearExpanded() {
    if (!expanded_ || expanded_->value().empty()) {
        return;
    }
    expanded_->set_value("", false); ///< Do not fetch versions for the previous project.
}

bool PlaylistTree::versionsReady(std::int64_t playlistId) const {
    const int index = findPlaylistIndex(playlistId);
    if (index < 0) {
        return false;
    }
    return nodes_[static_cast<std::size_t>(index)].versions_loaded;
}

// ---------------------------------------------------------------------------
// Loads. Names stop. Versions of one playlist do not.
// ---------------------------------------------------------------------------

bool PlaylistTree::checkResultViewIsPlaylist() const {
    return dal::resultView() == ResultView::Playlist;
}

namespace {

/**
 * @brief Shelf playlist Where. The playlist list stays project-scoped.
 * @return The playlist FieldExpr, or null when no shelf is active or it has no playlist terms.
 */
std::shared_ptr<const pms::ExprNode> playlistShelfWhere() {
    if (!dal::hasActiveShelf()) {
        return nullptr; ///< No shelf: the project list is unfiltered.
    }
    return dal::activeShelfFilter("playlist"); ///< No playlist terms → null.
}

} // namespace

void PlaylistTree::loadPlaylistListAsync(const char *cause) {
    if (!checkResultViewIsPlaylist() || dal::selectedProject() == -1) {
        return; ///< Versions is showing, or no project is selected. Leave whatever clearPlaylists emptied.
    }
    next_cursor_.reset(); ///< A new first page replaces any pending continuation.
    more_incoming_ = false;
    const std::uint64_t requestId = ++(*playlist_request_id_); ///< Stop the name fetch already running.
    trace::load(requestId, "playlist_tree", cause);
    trace::load(requestId, "playlist_count", cause);
    const std::int64_t projectId = dal::selectedProject();
    const std::optional<std::string> nameOrId = activeSearchQuery();
    const std::shared_ptr<const pms::ExprNode> where = playlistShelfWhere();
    CatalogLoadRequest request =
        makeCatalogRequest(&panel_, CatalogKind::PlaylistTree, requestId, projectId);
    request.name_or_id = nameOrId;
    request.where = where;
    request.generation = playlist_request_id_; ///< The worker stops before the next find when this moves.
    launchCatalogLoad(panel_.system(), std::move(request));
    CatalogLoadRequest counts =
        makeCatalogRequest(&panel_, CatalogKind::PlaylistCount, requestId, projectId);
    counts.name_or_id = nameOrId;
    counts.where = where;
    counts.generation = playlist_request_id_; ///< Drop a stale footer with the pages.
    launchCatalogLoad(panel_.system(), std::move(counts));
}

void PlaylistTree::loadPlaylistsFromNameOrIdAsync(const std::string &text) {
    // Empty text clears the filter and reloads.
    trace::info("ui search catalog=playlist text=" + trace::quoted(text));
    search_query_ = text; ///< Empty clears the filter; the DAL trims before Where.
    loadPlaylistListAsync("search");
}

void PlaylistTree::loadMorePlaylistsAsync() {
    if (dal::selectedProject() == -1 || !next_cursor_ || more_incoming_) {
        return; ///< Nothing left to fetch, or a more-page is already on the way.
    }
    trace::info("ui scroll catalog=playlist"); ///< The next playlist page follows this line.
    more_incoming_ = true;
    const std::uint64_t requestId = playlist_request_id_->load(); ///< Same generation as the first page.
    trace::load(requestId, "playlist_tree", "scroll");
    CatalogLoadRequest request = makeCatalogRequest(
        &panel_, CatalogKind::PlaylistTree, requestId, dal::selectedProject());
    request.cursor = next_cursor_;
    request.name_or_id = activeSearchQuery();
    request.where = playlistShelfWhere();
    request.generation = playlist_request_id_; ///< Drop the page when clearPlaylists moves the id.
    launchCatalogLoad(panel_.system(), std::move(request));
}

void PlaylistTree::clearPlaylists() {
    ++(*playlist_request_id_); ///< Drop pages that still belong to the previous project.
    next_cursor_.reset();
    more_incoming_ = false;
    clearFooterValue();
    clearPlaylistsLoadedFlag();
    clearExpanded();
    removePlaylistCards();
}

void PlaylistTree::removePlaylistCards() {
    if (deferToUi([this]() { removePlaylistCards(); })) {
        return; ///< The TreeView drops its rows on the UI thread.
    }
    uploaded_movie_by_id_.clear();
    rows_.beginReset(); ///< Drop every header and version before the vector is empty.
    nodes_.clear();
    rows_.endReset();
}

void PlaylistTree::removePlaylistCards(std::int64_t playlistId) {
    if (deferToUi([this, playlistId]() { removePlaylistCards(playlistId); })) {
        return; ///< The TreeView drops these version rows on the UI thread.
    }
    const int index = findPlaylistIndex(playlistId);
    if (index < 0) {
        return; ///< The playlist left the list before its versions were cleared.
    }
    PlaylistNode &node = nodes_[static_cast<std::size_t>(index)];
    if (!node.versions.empty()) {
        const QModelIndex parent = rows_.playlistIndex(index);
        const int last = static_cast<int>(node.versions.size()) - 1;
        rows_.beginRemove(parent, 0, last); ///< The first page replaces this playlist's versions.
        node.versions.clear();
        node.elements.clear();
        rows_.endRemove();
        return;
    }
    node.versions.clear();
    node.elements.clear();
}

void PlaylistTree::clearPlaylistsLoadedFlag() {
    if (playlists_loaded_) {
        playlists_loaded_->set_value(false); ///< An empty tree is a load in progress, not a result.
    }
}

void PlaylistTree::markPlaylistsLoaded() {
    if (playlists_loaded_) {
        playlists_loaded_->set_value(true); ///< Zero rows is still a finished load.
    }
}

void PlaylistTree::loadVersionsForPlaylistAsync(std::int64_t playlistId, const char *cause) {
    const std::uint64_t requestId = playlist_request_id_->load();
    trace::load(requestId, "playlist_versions", cause);
    CatalogLoadRequest request = makeCatalogRequest(
        &panel_,
        CatalogKind::PlaylistVersions,
        requestId,
        dal::selectedProject());
    request.playlist_id = playlistId;
    launchCatalogLoad(panel_.system(), std::move(request));
}

void PlaylistTree::reloadExpanded() {
    if (!checkResultViewIsPlaylist() || dal::selectedProject() == -1 || !expanded_) {
        return; ///< Versions does not reload a playlist.
    }
    const std::string name = expanded_->value();
    if (name.empty()) {
        return;
    }
    const int index = findPlaylistIndexByName(name);
    if (index < 0) {
        return;
    }
    nodes_[static_cast<std::size_t>(index)].versions_loaded = false; ///< The next page replaces these versions.
    loadVersionsForPlaylistAsync(nodes_[static_cast<std::size_t>(index)].header.id(), "reload");
}

// ---------------------------------------------------------------------------
// Tree. The first name page replaces nodes. A later page inserts them.
// ---------------------------------------------------------------------------

std::size_t PlaylistTree::playlistNodeCount() const { return nodes_.size(); }

void PlaylistTree::updatePlaylistFooter(
    std::uint64_t requestId, const utility::JsonStore &payload) {
    if (requestId != playlist_request_id_->load()) {
        trace::drop("playlist_count", requestId); ///< clearPlaylists bumped the id on selection change.
        return;
    }
    playlist_total_ = payload.value("playlists", 0);
    const std::size_t total =
        playlist_total_ < 0 ? std::size_t{0} : static_cast<std::size_t>(playlist_total_);
    trace::apply(requestId, "playlist_count", total);
    refreshFooterValue();
}

void PlaylistTree::refreshFooterValue() {
    if (!footer_) {
        return;
    }
    footer_->set_value(formatPlaylistFooter(playlistNodeCount(), playlist_total_));
}

void PlaylistTree::clearFooterValue() {
    playlist_total_ = -1;
    if (footer_) {
        footer_->set_value("");
    }
}

int PlaylistTree::findPlaylistIndex(std::int64_t playlistId) const {
    for (int index = 0; index < static_cast<int>(nodes_.size()); ++index) {
        if (nodes_[static_cast<std::size_t>(index)].header.id() == playlistId) {
            return index;
        }
    }
    return -1;
}

int PlaylistTree::findPlaylistIndexByName(const std::string &name) const {
    for (int index = 0; index < static_cast<int>(nodes_.size()); ++index) {
        if (nodes_[static_cast<std::size_t>(index)].header.name() == name) {
            return index;
        }
    }
    return -1;
}

bool PlaylistTree::playlistNameBefore(const PlaylistNode &left, const PlaylistNode &right) const {
    static const QCollator order = [] {
        QCollator collator;
        collator.setCaseSensitivity(Qt::CaseInsensitive); ///< `a` comes before `B`.
        return collator;
    }();
    const int nameOrder = order.compare(
        QString::fromStdString(left.header.name()), QString::fromStdString(right.header.name()));
    if (nameOrder != 0) {
        return nameOrder < 0; ///< Different names: the earlier name comes first.
    }
    return left.header.id() < right.header.id();
}

void PlaylistTree::assignToken(PlaylistNode &node) {
    if (node.token == 0) {
        node.token = rows_.issueToken(); ///< An insert must not renumber rows already on screen.
    }
}

void PlaylistTree::insertPlaylist(PlaylistNode node) {
    assignToken(node);
    int index = 0;
    while (index < static_cast<int>(nodes_.size()) &&
           playlistNameBefore(nodes_[static_cast<std::size_t>(index)], node)) {
        ++index; ///< Keep the alphabetic order without moving rows already on screen.
    }
    rows_.beginInsert(QModelIndex(), index, index);
    nodes_.insert(nodes_.begin() + index, std::move(node));
    rows_.endInsert();
}

void PlaylistTree::setPlaylistOpen(const QString &name, bool open) {
    const std::string text = name.toStdString();
    const int index = findPlaylistIndexByName(text);
    if (index < 0 || !expanded_) {
        return;
    }
    if (nodes_[static_cast<std::size_t>(index)].open == open) {
        return;
    }
    PlaylistCardUpdate update;
    update.kind = PlaylistCardUpdate::Kind::Open;
    update.name = text;
    update.open = open;
    updatePlaylistCards(update);
    if (!open) {
        if (expanded_->value() == text) {
            expanded_->set_value("", false); ///< Closing must not start another version load.
        }
        return;
    }
    expanded_->set_value(text); ///< attribute_changed loads versions when they are missing.
}

bool PlaylistTree::isPlaylistOpen(int playlistIndex) const {
    if (playlistIndex < 0 || playlistIndex >= static_cast<int>(nodes_.size())) {
        return false;
    }
    return nodes_[static_cast<std::size_t>(playlistIndex)].open;
}

void PlaylistTree::updatePlaylistList(
    std::uint64_t requestId, bool append, const utility::JsonStore &payload) {
    if (requestId != playlist_request_id_->load()) {
        trace::drop("playlist_tree", requestId); ///< clearPlaylists bumped the id on selection change.
        return;
    }
    more_incoming_ = false; ///< This page arrived; another more-request may start.
    if (payload.contains("next_cursor") && payload.at("next_cursor").is_string()) {
        next_cursor_ = payload.at("next_cursor").get<std::string>();
    } else {
        next_cursor_.reset(); ///< Last page, or a payload without a continuation.
    }
    const utility::JsonStore rowsJson =
        payload.contains("rows") ? utility::JsonStore(payload.at("rows")) : payload;
    trace::apply(requestId, "playlist_tree", rowsJson.is_array() ? rowsJson.size() : std::size_t{0});
    addPlaylistCards(rowsFromJson<poco::Playlist>(rowsJson), append, requestId);
}

void PlaylistTree::addPlaylistCards(
    std::vector<poco::Playlist> rows, bool append, std::uint64_t requestId) {
    if (deferToUi([this, rows, append, requestId]() {
            addPlaylistCards(rows, append, requestId);
        })) {
        return; ///< The TreeView inserts these playlists on the UI thread.
    }
    if (requestId != playlist_request_id_->load()) {
        trace::drop("playlist_tree", requestId); ///< clearPlaylists bumped the id before this page was shown.
        return;
    }
    if (!append) {
        std::vector<PlaylistNode> previous = std::move(nodes_);
        std::vector<PlaylistNode> next;
        for (const poco::Playlist &row : rows) {
            const auto already = std::find_if(next.begin(), next.end(), [&row](const PlaylistNode &node) {
                return node.header.id() == row.id;
            });
            if (already != next.end()) {
                continue; ///< This page repeats a playlist already kept.
            }
            const auto kept = std::find_if(
                previous.begin(), previous.end(), [&row](const PlaylistNode &node) {
                    return node.header.id() == row.id;
                });
            if (kept != previous.end()) {
                next.push_back(std::move(*kept)); ///< Keep versions already loaded on this playlist.
                continue;
            }
            PlaylistNode created{PlaylistCard(row), false, false, 0, {}, {}};
            assignToken(created);
            next.push_back(std::move(created));
        }
        std::sort(next.begin(), next.end(), [this](const PlaylistNode &left, const PlaylistNode &right) {
            return playlistNameBefore(left, right);
        });
        rows_.beginReset();
        nodes_ = std::move(next);
        rows_.endReset();
    } else {
        for (const poco::Playlist &row : rows) {
            if (findPlaylistIndex(row.id) >= 0) {
                continue; ///< This page repeats a playlist already in the tree.
            }
            insertPlaylist(PlaylistNode{PlaylistCard(row), false, false, 0, {}, {}});
        }
    }
    refreshFooterValue(); ///< Show how many names are loaded versus the server total.
    markPlaylistsLoaded();
}

void PlaylistTree::updateVersionsForPlaylist(
    std::int64_t playlistId, bool append, const utility::JsonStore &payload) {
    const std::vector<poco::VersionListElement> rows =
        rowsFromJson<poco::VersionListElement>(payload);
    if (!append) {
        removePlaylistCards(playlistId); ///< The first page replaces the versions already stored.
    }
    addPlaylistCards(playlistId, rows);
    schedulePlaylistThumbs(rows); ///< Thumbs do not wait for the insert.
    schedulePlaylistTranscoded(rows);
    stampPlaylistThumbs(); ///< A file stored earlier can show with this page.
}

void PlaylistTree::addPlaylistCards(
    std::int64_t playlistId, std::vector<poco::VersionListElement> rows) {
    if (deferToUi([this, playlistId, rows]() { addPlaylistCards(playlistId, rows); })) {
        return; ///< The TreeView inserts these versions on the UI thread.
    }
    const int index = findPlaylistIndex(playlistId);
    if (index < 0) {
        return; ///< The playlist left the list before this page arrived.
    }
    PlaylistNode &node = nodes_[static_cast<std::size_t>(index)];
    const std::size_t oldCount = node.elements.size();
    node.elements.insert(node.elements.end(), rows.begin(), rows.end());
    const std::vector<std::string> labels = buildUniqueLabels(node.elements);
    PlaylistCardUpdate labelUpdate;
    labelUpdate.kind = PlaylistCardUpdate::Kind::Labels;
    labelUpdate.playlistId = playlistId;
    labelUpdate.labels = labels;
    updatePlaylistCards(labelUpdate); ///< A repeated name gains its id on the cards already stored.
    const std::int64_t projectId = dal::selectedProject();
    std::vector<VersionCard> added;
    added.reserve(node.elements.size() - oldCount);
    for (std::size_t cardIndex = oldCount; cardIndex < node.elements.size(); ++cardIndex) {
        const poco::VersionListElement &element = node.elements[cardIndex];
        VersionCard card(element, labels[cardIndex]);
        const std::string image = projectId == -1 ? std::string() : thumbFor(projectId, element.id);
        if (!image.empty()) {
            card.setImage(image);
        }
        const auto uploaded = uploaded_movie_by_id_.find(element.id);
        if (uploaded != uploaded_movie_by_id_.end()) {
            poco::VersionTranscodedMedia media;
            media.id = element.id;
            media.uploaded_movie = uploaded->second;
            card.setTranscoded(media);
        }
        added.push_back(std::move(card));
    }
    if (!added.empty()) {
        const int first = static_cast<int>(oldCount);
        const int last = first + static_cast<int>(added.size()) - 1;
        rows_.beginInsert(rows_.playlistIndex(index), first, last); ///< Keep link order from the catalog pages.
        node.versions.insert(
            node.versions.end(),
            std::make_move_iterator(added.begin()),
            std::make_move_iterator(added.end()));
        rows_.endInsert();
    }
    if (rows.size() < dal::readPageLimit()) {
        node.versions_loaded = true; ///< A short page is the last page.
    }
}

void PlaylistTree::updatePlaylistCards(const PlaylistCardUpdate &update) {
    if (deferToUi([this, update]() { updatePlaylistCards(update); })) {
        return; ///< The TreeView reads the new field on the UI thread.
    }
    if (update.kind == PlaylistCardUpdate::Kind::Open) {
        const int index = findPlaylistIndexByName(update.name);
        if (index < 0) {
            return;
        }
        PlaylistNode &node = nodes_[static_cast<std::size_t>(index)];
        if (node.open == update.open) {
            return;
        }
        node.open = update.open; ///< The next reset expands this row again.
        rows_.notifyIndex(rows_.playlistIndex(index), {PlaylistRowsModel::OpenRole});
        return;
    }
    if (update.kind == PlaylistCardUpdate::Kind::Labels) {
        const int index = findPlaylistIndex(update.playlistId);
        if (index < 0) {
            return;
        }
        PlaylistNode &node = nodes_[static_cast<std::size_t>(index)];
        const std::size_t count = std::min(node.versions.size(), update.labels.size());
        for (std::size_t cardIndex = 0; cardIndex < count; ++cardIndex) {
            VersionCard &card = node.versions[cardIndex];
            if (card.name() == update.labels[cardIndex]) {
                continue;
            }
            card.setLabel(update.labels[cardIndex]); ///< A repeated name gains its id once the new page arrives.
            rows_.notifyIndex(
                rows_.versionIndex(index, static_cast<int>(cardIndex)),
                {PlaylistRowsModel::NameRole});
        }
        return;
    }
    if (update.kind == PlaylistCardUpdate::Kind::Movies) {
        bool changed = false;
        for (const auto &[id, uploaded] : update.movies) {
            if (uploaded.empty()) {
                continue;
            }
            uploaded_movie_by_id_[id] = uploaded;
            changed = true;
        }
        if (!changed) {
            return;
        }
        for (int index = 0; index < static_cast<int>(nodes_.size()); ++index) {
            PlaylistNode &node = nodes_[static_cast<std::size_t>(index)];
            for (int version = 0; version < static_cast<int>(node.versions.size()); ++version) {
                VersionCard &card = node.versions[static_cast<std::size_t>(version)];
                const auto found = uploaded_movie_by_id_.find(card.id());
                if (found == uploaded_movie_by_id_.end() || card.uploadedMovie() == found->second) {
                    continue;
                }
                poco::VersionTranscodedMedia media;
                media.id = card.id();
                media.uploaded_movie = found->second;
                card.setTranscoded(media);
                rows_.notifyIndex(
                    rows_.versionIndex(index, version), {PlaylistRowsModel::UploadedMovieRole});
            }
        }
        return;
    }
    if (update.projectId == -1) {
        return;
    }
    for (int index = 0; index < static_cast<int>(nodes_.size()); ++index) {
        PlaylistNode &node = nodes_[static_cast<std::size_t>(index)];
        for (int version = 0; version < static_cast<int>(node.versions.size()); ++version) {
            VersionCard &card = node.versions[static_cast<std::size_t>(version)];
            const std::string image = thumbFor(update.projectId, card.id());
            if (card.image() == image) {
                continue;
            }
            card.setImage(image);
            rows_.notifyIndex(rows_.versionIndex(index, version), {PlaylistRowsModel::ImageRole});
        }
    }
}

void PlaylistTree::stampPlaylistThumbs() {
    if (dal::selectedProject() == -1) {
        return;
    }
    PlaylistCardUpdate update;
    update.kind = PlaylistCardUpdate::Kind::Images;
    update.projectId = dal::selectedProject();
    updatePlaylistCards(update);
}

void PlaylistTree::schedulePlaylistThumbs(const std::vector<poco::VersionListElement> &rows) {
    const std::int64_t projectId = dal::selectedProject();
    if (projectId == -1 || rows.empty()) {
        return;
    }
    std::vector<std::int64_t> versionIds;
    versionIds.reserve(rows.size());
    for (const poco::VersionListElement &row : rows) {
        versionIds.push_back(row.id);
    }
    const caf::weak_actor_ptr panel = caf::actor_cast<caf::weak_actor_ptr>(&panel_);
    const std::uint64_t requestId = playlist_request_id_->load();
    scheduleThumbs(
        projectId,
        requestId,
        "playlist_version_thumbs",
        std::move(versionIds),
        [panel, projectId, requestId](std::vector<std::pair<std::int64_t, std::string>> ready) {
            if (ready.empty()) {
                return;
            }
            nlohmann::json body = nlohmann::json::array();
            for (auto &[id, fileUrl] : ready) {
                body.push_back({{"versionId", id}, {"image", std::move(fileUrl)}});
            }
            sendCatalog(
                panel,
                requestId,
                "playlist_version_thumbs",
                projectId,
                {},
                false,
                utility::JsonStore(std::move(body)));
        });
}

void PlaylistTree::schedulePlaylistTranscoded(const std::vector<poco::VersionListElement> &rows) {
    const std::int64_t projectId = dal::selectedProject();
    if (projectId == -1 || rows.empty()) {
        return;
    }
    const caf::weak_actor_ptr panel = caf::actor_cast<caf::weak_actor_ptr>(&panel_);
    const std::uint64_t requestId = playlist_request_id_->load();
    scheduleVersionTranscodedResolve(
        projectId,
        requestId,
        "playlist_version_transcoded",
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
                "playlist_version_transcoded",
                projectId,
                {},
                false,
                utility::JsonStore(std::move(body)));
        });
}

void PlaylistTree::applyPlaylistTranscoded(const utility::JsonStore &payload) {
    if (!payload.is_array() || payload.empty()) {
        return;
    }
    PlaylistCardUpdate update;
    update.kind = PlaylistCardUpdate::Kind::Movies;
    for (const auto &entry : payload) {
        if (!entry.contains("versionId") || !entry.contains("uploadedMovie")) {
            continue;
        }
        const std::string uploaded = entry["uploadedMovie"].get<std::string>();
        if (uploaded.empty()) {
            continue;
        }
        update.movies.emplace_back(entry["versionId"].get<std::int64_t>(), uploaded);
    }
    if (update.movies.empty()) {
        return;
    }
    updatePlaylistCards(update);
}

// ---------------------------------------------------------------------------
// Pages. The worker mail is accepted here, then handed to the tree.
// ---------------------------------------------------------------------------

caf::message_handler PlaylistTree::message_handler_extensions() {
    auto apply = [this](
                     std::uint64_t requestId,
                     const std::string &catalog,
                     std::int64_t projectId,
                     bool append,
                     std::int64_t playlistId,
                     const utility::JsonStore &payload) {
        if (dal::selectedProject() != projectId) {
            trace::drop(catalog.c_str(), requestId); ///< The user picked another project.
            return;
        }
        if (catalog == "playlist_count") {
            updatePlaylistFooter(requestId, payload);
            return;
        }
        if (catalog == "playlist_tree") {
            updatePlaylistList(requestId, append, payload);
            return;
        }
        if (catalog == "playlist_version_thumbs") {
            rememberThumbs(projectId, payload); ///< Cards can reuse these URLs via thumbFor.
            stampPlaylistThumbs();
            return;
        }
        if (catalog == "playlist_version_transcoded") {
            applyPlaylistTranscoded(payload);
            return;
        }
        const std::size_t rows = payload.is_array() ? payload.size() : std::size_t{0};
        trace::apply(requestId, "playlist_versions", rows);
        updateVersionsForPlaylist(
            playlistId, append, payload); ///< Version pages are not dropped when the name id moves.
    };
    caf::detail::behavior_impl::pointer handler =
        caf::make_counted<PlaylistPageHandler>(std::move(apply));
    return caf::message_handler{std::move(handler)};
}

} // namespace xstudio::mikros_shotbrowser
