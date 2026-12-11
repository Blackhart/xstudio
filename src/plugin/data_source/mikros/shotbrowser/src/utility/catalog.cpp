// SPDX-License-Identifier: Apache-2.0
/**
 * @file utility/catalog.cpp
 * @brief Detached catalog actor and the page mail each screen receives.
 */

#include "utility/catalog.hpp"

#include "pms/find_trace.hpp"

#include "xstudio/utility/logging.hpp"

#include <caf/actor_system.hpp>
#include <caf/event_based_actor.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace trace = xstudio::mikros_shotbrowser::log;

using namespace xstudio;
using namespace xstudio::mikros_shotbrowser;

namespace xstudio::mikros_shotbrowser {

VersionParents readVersionParents() {
    VersionParents parents;
    if (dal::selectedSequence() != -1) {
        parents.sequenceId = dal::selectedSequence(); ///< The shot tree stored this id.
    }
    if (dal::selectedShot() != -1) {
        parents.shotId = dal::selectedShot();
    }
    if (dal::selectedAsset() != -1) {
        parents.assetId = dal::selectedAsset(); ///< The asset combo stored this id.
    }
    return parents;
}

/**
 * @brief Records which sequence, shot, and asset a version page was loaded for.
 *
 * The panel drops the page when the user has changed any of those three.
 * @param parents Sequence, shot, and asset ids captured when the load started.
 * @return The filter carried with every page of that load.
 */
PageScope pageScope(const VersionParents &parents) {
    PageScope scope;
    scope.has_sequence = parents.sequenceId.has_value();
    scope.sequence_id = parents.sequenceId.value_or(0);
    scope.has_shot = parents.shotId.has_value();
    scope.shot_id = parents.shotId.value_or(0);
    scope.has_asset = parents.assetId.has_value();
    scope.asset_id = parents.assetId.value_or(0);
    return scope;
}

void sendCatalog(
    const caf::weak_actor_ptr &weak,
    std::uint64_t requestId,
    const std::string &catalog,
    std::int64_t projectId,
    const PageScope &scope,
    bool append,
    utility::JsonStore payload) {
    if (auto handle = weak.lock()) {
        anon_mail(
            data_source::put_data_atom_v,
            requestId,
            catalog,
            projectId,
            scope.has_sequence,
            scope.sequence_id,
            scope.has_shot,
            scope.shot_id,
            scope.has_asset,
            scope.asset_id,
            scope.has_playlist,
            scope.playlist_id,
            append,
            std::move(payload))
            .send(caf::actor_cast<caf::actor>(handle));
    }
}

namespace {

/**
 * @brief Writes one ShotGrid timing line for a version-list find.
 * @param event `enter` or `exit`.
 * @param request_id Version-list generation.
 * @param catalog `version` or `version_count`.
 * @param elapsed_ms Milliseconds since enter. Zero on enter.
 */
void logVersionShotGrid(
    const char *event, std::uint64_t request_id, const char *catalog, long long elapsed_ms) {
    if (std::strcmp(event, "enter") == 0) {
        spdlog::info(
            "[mikros] version-list shotgrid enter catalog={} request={}", catalog, request_id);
        return;
    }
    spdlog::info(
        "[mikros] version-list shotgrid exit catalog={} request={} ms={}",
        catalog,
        request_id,
        elapsed_ms);
}

/** @brief Installs the ShotGrid timing sink once. */
void installVersionShotGridLog() {
    static const bool installed = [] {
        pms::setFindTraceLogger(&logVersionShotGrid);
        return true;
    }();
    (void)installed;
}

/**
 * @brief Times one version-list DAL call, including the wait for the cache lock.
 *
 * Publishes the request id so the ShotGrid HTTP lines use the same id.
 */
struct VersionQueryTimer {
    const char *catalog = "";     ///< `version` or `version_count`.
    std::uint64_t request_id = 0; ///< Version-list generation.
    std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
    pms::FindTraceScope scope; ///< Visible to ShotGrid for this call.

    /**
     * @brief Starts the query timer and the ShotGrid trace.
     * @param catalogName `version` or `version_count`.
     * @param requestId Version-list generation.
     */
    VersionQueryTimer(const char *catalogName, std::uint64_t requestId)
        : catalog(catalogName), request_id(requestId), scope(requestId, catalogName) {
        installVersionShotGridLog(); ///< The HTTP lines need the sink before find runs.
        spdlog::info(
            "[mikros] version-list query enter catalog={} request={}", catalog, request_id);
    }

    /** @brief Logs the elapsed time, including time spent waiting on the cache lock. */
    ~VersionQueryTimer() {
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - started);
        spdlog::info(
            "[mikros] version-list query exit catalog={} request={} ms={}",
            catalog,
            request_id,
            elapsed.count());
    }
};

/**
 * @brief Logs a version-list worker that stopped because a newer load started.
 * @param catalog `version` or `version_count`.
 * @param request Load whose id is no longer current.
 */
void logVersionAbort(const char *catalog, const CatalogLoadRequest &request) {
    const std::uint64_t current = request.generation ? request.generation->load() : 0;
    spdlog::info(
        "[mikros] version-list abort where=before-shotgrid catalog={} request={} current={}",
        catalog,
        request.request_id,
        current);
}

std::mutex parkedMutex; ///< Serializes park and take. The actor runs on another thread.
std::uint64_t nextToken = 0; ///< Zero is never issued. A missing take stays distinguishable.
std::unordered_map<std::uint64_t, std::shared_ptr<CatalogLoadRequest>> parked;

/**
 * @brief Stores one catalog request and returns the token mailed to its actor.
 * @param request Catalog, request id, project, and parents.
 * @return Token the actor passes to `take`.
 */
std::uint64_t park(CatalogLoadRequest request) {
    std::lock_guard<std::mutex> lock(parkedMutex); ///< The actor may take while another load parks.
    const std::uint64_t token = ++nextToken; ///< uint64_t is registered before the actor system starts.
    parked.emplace(token, std::make_shared<CatalogLoadRequest>(std::move(request)));
    return token;
}

/**
 * @brief Removes one parked catalog request.
 * @param token Value mailed to the actor.
 * @return The request, or empty when the token was never parked.
 */
std::shared_ptr<CatalogLoadRequest> take(std::uint64_t token) {
    std::lock_guard<std::mutex> lock(parkedMutex); ///< park may run on the panel thread.
    const auto found = parked.find(token);
    if (found == parked.end()) {
        return {}; ///< The actor quits when the token is unknown.
    }
    auto request = std::move(found->second);
    parked.erase(found);
    return request;
}

} // namespace

void launchCatalogLoad(caf::actor_system &system, CatalogLoadRequest request) {
    const std::uint64_t token = park(std::move(request)); ///< The struct never enters a CAF message.
    auto worker = system.spawn<CatalogLoadActor, caf::detached>();
    anon_mail(token).send(worker);
}

/**
 * @brief Fills the fields every catalog request carries.
 * @param panel Actor that receives the pages.
 * @param kind Catalog to load.
 * @param requestId Id the panel checks before applying a page.
 * @param projectId Project, or 0 for the project catalog.
 * @return A request with no sequence, shot, asset, or playlist parent yet.
 */
CatalogLoadRequest makeCatalogRequest(
    caf::event_based_actor *panel,
    CatalogKind kind,
    std::uint64_t requestId,
    std::int64_t projectId) {
    CatalogLoadRequest request;
    request.kind = kind;
    request.panel = caf::actor_cast<caf::weak_actor_ptr>(panel);
    request.request_id = requestId;
    request.project_id = projectId;
    return request;
}

/**
 * @brief Reads the sequence, shot, and asset the version load was started with.
 * @param request Load whose filter may name those three.
 * @return The filter a later page must still match.
 */
VersionParents versionParentsOf(const CatalogLoadRequest &request) {
    return VersionParents{request.sequence, request.shot, request.asset};
}

void executeCatalogLoad(const CatalogLoadRequest &request) {
    switch (request.kind) {
    case CatalogKind::Project:
        publishPages<poco::Project>(
            request.panel,
            request.request_id,
            "project",
            0,
            [](const std::optional<std::string> &cursor) {
                return dal::findProjects(dal::readPageLimit(), cursor);
            },
            {},
            request.generation);
        return;
    case CatalogKind::ShotTree: {
        std::optional<std::string> cursor;
        bool append = false;
        for (;;) {
            if (request.generation && request.generation->load() != request.request_id) {
                break; ///< A newer load started. Do not call the DAL again.
            }
            const dal::RowPage<poco::SequenceShots> page =
                dal::findSequenceShots(request.project_id, dal::readPageLimit(), cursor);
            sendCatalog(
                request.panel,
                request.request_id,
                "shot_tree",
                request.project_id,
                {},
                append,
                rowsToJson(page.rows));
            if (!page.next_cursor) {
                break;
            }
            cursor = page.next_cursor;
            append = true;
        }
        return;
    }
    case CatalogKind::ShotTreeCount: {
        if (request.generation && request.generation->load() != request.request_id) {
            return; ///< A newer load started. Do not call the DAL.
        }
        utility::JsonStore counts;
        counts["sequences"] = dal::getNumberOfSequences(request.project_id);
        counts["shots"] = dal::getNumberOfShots(request.project_id);
        sendCatalog(
            request.panel,
            request.request_id,
            "shot_tree_count",
            request.project_id,
            {},
            false,
            std::move(counts));
        return;
    }
    case CatalogKind::Asset: {
        if (request.generation && request.generation->load() != request.request_id) {
            return; ///< A newer load started before this find.
        }
        const dal::RowPage<poco::Asset> page = dal::findAssets(
            request.project_id, dal::readPageLimit(), request.cursor, request.name_or_id);
        nlohmann::json body;
        body["rows"] = static_cast<nlohmann::json>(rowsToJson(page.rows));
        if (page.next_cursor) {
            body["next_cursor"] = *page.next_cursor; ///< Opaque token for loadMoreAssetsAsync.
        } else {
            body["next_cursor"] = nullptr; ///< No further page.
        }
        sendCatalog(
            request.panel,
            request.request_id,
            "asset",
            request.project_id,
            {},
            request.cursor.has_value(), ///< First page replaces; a cursor page appends.
            utility::JsonStore(std::move(body)));
        return;
    }
    case CatalogKind::AssetCount: {
        if (request.generation && request.generation->load() != request.request_id) {
            return; ///< A newer load started. Do not call the DAL.
        }
        utility::JsonStore counts;
        counts["assets"] = dal::getNumberOfAssets(request.project_id, request.name_or_id);
        sendCatalog(
            request.panel,
            request.request_id,
            "asset_count",
            request.project_id,
            {},
            false,
            std::move(counts));
        return;
    }
    case CatalogKind::Version: {
        const VersionParents parents = versionParentsOf(request);
        if (request.generation && request.generation->load() != request.request_id) {
            logVersionAbort("version", request); ///< The HTTP would only block the next click.
            return;
        }
        [[maybe_unused]] const VersionQueryTimer timing("version", request.request_id);
        const dal::RowPage<poco::VersionListElement> page = dal::findVersionListElements(
            request.project_id,
            dal::readPageLimit(),
            request.cursor,
            parents.sequenceId,
            parents.shotId,
            parents.assetId,
            std::nullopt,
            request.name_or_id,
            request.where,
            request.sort);
        nlohmann::json body;
        body["rows"] = static_cast<nlohmann::json>(rowsToJson(page.rows));
        if (page.next_cursor) {
            body["next_cursor"] = *page.next_cursor; ///< Opaque token for loadMoreVersionsAsync.
        } else {
            body["next_cursor"] = nullptr; ///< No further page.
        }
        sendCatalog(
            request.panel,
            request.request_id,
            "version",
            request.project_id,
            pageScope(parents),
            request.cursor.has_value(), ///< First page replaces; a cursor page appends.
            utility::JsonStore(std::move(body)));
        return;
    }
    case CatalogKind::VersionCount: {
        const VersionParents parents = versionParentsOf(request);
        if (request.generation && request.generation->load() != request.request_id) {
            logVersionAbort("version_count", request); ///< The HTTP would only block the next click.
            return;
        }
        [[maybe_unused]] const VersionQueryTimer timing("version_count", request.request_id);
        utility::JsonStore counts;
        counts["versions"] = dal::getNumberOfVersions(
            request.project_id,
            parents.sequenceId,
            parents.shotId,
            parents.assetId,
            std::nullopt,
            request.name_or_id,
            request.where);
        sendCatalog(
            request.panel,
            request.request_id,
            "version_count",
            request.project_id,
            pageScope(parents),
            false,
            std::move(counts));
        return;
    }
    case CatalogKind::PlaylistTree: {
        if (request.generation && request.generation->load() != request.request_id) {
            return; ///< A newer load started before this find.
        }
        const dal::RowPage<poco::Playlist> page = dal::findPlaylists(
            request.project_id,
            dal::readPageLimit(),
            request.cursor,
            request.name_or_id,
            request.where);
        nlohmann::json body;
        body["rows"] = static_cast<nlohmann::json>(rowsToJson(page.rows));
        if (page.next_cursor) {
            body["next_cursor"] = *page.next_cursor; ///< Opaque token for loadMorePlaylistsAsync.
        } else {
            body["next_cursor"] = nullptr; ///< No further page.
        }
        sendCatalog(
            request.panel,
            request.request_id,
            "playlist_tree",
            request.project_id,
            {},
            request.cursor.has_value(), ///< First page replaces; a cursor page appends.
            utility::JsonStore(std::move(body)));
        return;
    }
    case CatalogKind::PlaylistCount: {
        if (request.generation && request.generation->load() != request.request_id) {
            return; ///< A newer load started. Do not call the DAL.
        }
        utility::JsonStore counts;
        counts["playlists"] =
            dal::getNumberOfPlaylists(request.project_id, request.name_or_id, request.where);
        sendCatalog(
            request.panel,
            request.request_id,
            "playlist_count",
            request.project_id,
            {},
            false,
            std::move(counts));
        return;
    }
    case CatalogKind::PlaylistVersions: {
        PageScope scope;
        scope.has_playlist = true;
        scope.playlist_id = request.playlist_id; ///< The panel writes these versions into that node.
        const std::vector<poco::PlaylistVersionLink> links =
            dal::findPlaylistVersionLinks(request.playlist_id);
        std::vector<std::int64_t> versionIds;
        versionIds.reserve(links.size());
        for (const poco::PlaylistVersionLink &link : links) {
            versionIds.push_back(link.id);
        }
        if (versionIds.empty()) {
            sendCatalog(
                request.panel,
                request.request_id,
                "playlist_versions",
                request.project_id,
                scope,
                false,
                rowsToJson(std::vector<poco::VersionListElement>{}));
            return;
        }
        const std::size_t pageLimit = dal::readPageLimit();
        bool append = false;
        for (std::size_t offset = 0; offset < versionIds.size(); offset += pageLimit) {
            const std::size_t end = std::min(offset + pageLimit, versionIds.size());
            const std::vector<std::int64_t> chunk(
                versionIds.begin() + static_cast<std::ptrdiff_t>(offset),
                versionIds.begin() + static_cast<std::ptrdiff_t>(end));
            const std::vector<poco::VersionListElement> rows =
                dal::findVersionListElementsByIds(chunk);
            sendCatalog(
                request.panel,
                request.request_id,
                "playlist_versions",
                request.project_id,
                scope,
                append,
                rowsToJson(rows));
            append = true;
        }
        return;
    }
    }
}

CatalogLoadActor::CatalogLoadActor(caf::actor_config &cfg) : caf::event_based_actor(cfg) {}

const char *CatalogLoadActor::name() const { return "CatalogLoadActor"; }

caf::behavior CatalogLoadActor::make_behavior() {
    return {
        [this](std::uint64_t token) {
            const std::shared_ptr<CatalogLoadRequest> request = take(token);
            if (!request) {
                quit(); ///< A missing token has nothing to load.
                return;
            }
            try {
                executeCatalogLoad(*request); ///< Blocking find stays on this detached thread.
            } catch (const std::exception &caught) {
                // log::failure(caught); ///< A failed load must not take the panel down.
            }
            quit();
        },
    };
}

} // namespace xstudio::mikros_shotbrowser
