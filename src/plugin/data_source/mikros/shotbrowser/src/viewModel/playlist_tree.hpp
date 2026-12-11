// SPDX-License-Identifier: Apache-2.0
/**
 * @file viewModel/playlist_tree.hpp
 * @brief Playlist tree: paged names, and the versions of the playlist the user unfolded.
 */
#pragma once

#include "utility/catalog.hpp"
#include "viewModel/playlist_card.hpp"
#include "viewModel/playlist_rows_model.hpp"
#include "viewModel/version_card.hpp"

using namespace xstudio;

#include <QObject>
#include <QString>

#include <caf/message_handler.hpp>

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace xstudio::mikros_shotbrowser {

/**
 * @brief One playlist header and the version cards stored under it.
 */
struct PlaylistNode {
    PlaylistCard header; ///< Name row.
    bool open = false; ///< True when the view should expand this playlist again after a reset.
    bool versions_loaded = false; ///< True after the last version page.
    quintptr token = 0; ///< Stable model id. Zero until `issueToken`.
    std::vector<poco::VersionListElement> elements; ///< Catalog rows, in link order.
    std::vector<VersionCard> versions; ///< Display cards for `elements`.
};

/**
 * @brief View model of the playlist tree.
 *
 * Names use one request id and continue with `loadMorePlaylistsAsync`. Versions
 * of an unfolded playlist do not stop. `loadPlaylistListAsync` returns immediately.
 * Pages are applied in `message_handler_extensions`.
 */
class PlaylistTree : public QObject {
    Q_OBJECT
    Q_PROPERTY(QAbstractItemModel *rows READ rows CONSTANT)

  public:
    /**
     * @brief Publishes the empty playlist tree.
     * @param panel Panel actor. Attributes are created on it, and loads are spawned through it.
     */
    explicit PlaylistTree(plugin::StandardPlugin &panel);

    /**
     * @brief Tree model for the playlist `TreeView`.
     * @return The model that indexes `nodes_`.
     */
    [[nodiscard]] QAbstractItemModel *rows();

    /**
     * @brief Remembers that the view opened or closed this playlist.
     *
     * Opening writes `ExpandedPlaylist`, which loads versions when they are missing.
     * Closing clears that attribute when it still names this playlist.
     * @param name Playlist name shown on the header.
     * @param open True when the view expanded the row.
     */
    Q_INVOKABLE void setPlaylistOpen(const QString &name, bool open);

    /**
     * @brief True when this playlist should be expanded after a reset.
     * @param playlistIndex Index in `nodes_`.
     * @return The stored `open` flag, or false when the index is out of range.
     */
    Q_INVOKABLE bool isPlaylistOpen(int playlistIndex) const;

    /**
     * @brief Loads more playlist names, expands a playlist, runs a search, or opens a playlist.
     *
     * `LoadMorePlaylists` starts the next name page. `ExpandedPlaylist` starts a version load.
     * `PlaylistSearch` clears then reloads with the name-or-id filter.
     * `OpenPlaylist` calls `open_playlist` with the value of that write, on the actor thread.
     * Other attributes are ignored.
     * @param attr_uuid Attribute the panel changed.
     * @param role Role that changed. Only Value is a request.
     */
    void attribute_changed(const utility::Uuid &attr_uuid, int role);

    /**
     * @brief Loads the first name page when Playlist tab and project are set.
     *
     * Does not clear the tree; the panel calls `clearPlaylists` first when needed.
     * The request id always moves. Applies `search_query_` when set. Reads `dal::resultView`.
     * Returns before the pages arrive.
     * @param cause User action that started the load, such as `project` or `search`.
     */
    void loadPlaylistListAsync(const char *cause);

    /**
     * @brief Stores a name-or-id filter and loads the first matching name page.
     *
     * Empty text clears the filter and loads the unfiltered list. Does not clear the
     * tree; the caller runs `clearPlaylists` first. Returns before the pages arrive.
     * @param text Exact id (one all-digit token) or name tokens. Spaces separate substrings that must all appear. Trimmed by the DAL.
     */
    void loadPlaylistsFromNameOrIdAsync(const std::string &text);

    /**
     * @brief Loads the next playlist-name page when a continuation cursor remains.
     *
     * No-op when there is no cursor, a more-page is already incoming, or no project is
     * selected. Keeps the current request id and the active search filter. Returns before
     * the page arrives.
     */
    void loadMorePlaylistsAsync();

    /**
     * @brief Clears the playlist tree and stops a name fetch that is still running.
     *
     * The request id, the cursor, and `more_incoming_` move on the caller thread.
     * The empty tree is posted afterwards. The panel calls this before a reload, when
     * the project changes, or when the versions tab is showing. Does not clear `search_query_`.
     */
    void clearPlaylists();

    /**
     * @brief Reloads the versions of the playlist that is already unfolded.
     *
     * Reads `dal::resultView`. Versions does nothing. An empty unfold name does nothing.
     */
    void reloadExpanded();

    /**
     * @brief Handles `playlist_tree`, `playlist_count`, `playlist_versions`, and thumbs.
     * @return The playlist catalog handler.
     */
    caf::message_handler message_handler_extensions();

  private:
    friend class PlaylistRowsModel;

    /**
     * @brief Moves this tree onto the application thread.
     *
     * The playlist `TreeView` listens there. A `rowsInserted` emitted from the
     * actor thread is delivered later, after the rows have already moved.
     */
    void adoptUiThread();

    /**
     * @brief Posts `action` when this call is not on the thread that owns the tree.
     * @param action Work that reads or changes `nodes_` and `rows_`.
     * @return True when `action` was posted. The caller leaves the model untouched.
     */
    bool deferToUi(std::function<void()> action);

    /**
     * @brief Copies stored thumbnail URLs onto the version rows.
     */
    void stampPlaylistThumbs();

    /**
     * @brief Downloads missing thumbs for one playlist page (by version id).
     * @param rows Versions that just arrived for an unfolded playlist.
     */
    void schedulePlaylistThumbs(const std::vector<poco::VersionListElement> &rows);

    /**
     * @brief Checks local paths then batches signed URLs for one playlist page.
     * @param rows Versions that just arrived for an unfolded playlist.
     */
    void schedulePlaylistTranscoded(const std::vector<poco::VersionListElement> &rows);

    /**
     * @brief Stores signed uploaded-movie URLs and stamps them onto the tree.
     * @param payload Array of `{versionId, uploadedMovie}` from the catalog mail.
     */
    void applyPlaylistTranscoded(const utility::JsonStore &payload);

    /**
     * @brief Publishes the unfold name and the list attributes.
     * @param panel Panel actor that owns the attributes.
     */
    void initQmlAttributes(plugin::StandardPlugin &panel);

    /**
     * @brief Parses a QML JSON open request and forwards it to `open_playlist` in utility/media.
     * @param text Attribute value: playlistId, name.
     */
    void open_playlist(const std::string &text);

    /**
     * @brief True when the right tab is the playlist tree.
     * @return True when `dal::resultView` is `Playlist`.
     */
    bool checkResultViewIsPlaylist() const;

    /**
     * @brief Sets `PlaylistsLoaded` to false (loading / cleared).
     */
    void clearPlaylistsLoadedFlag();

    /**
     * @brief Sets `PlaylistsLoaded` to true (page applied, including zero rows).
     */
    void markPlaylistsLoaded();

    /**
     * @brief Loads the versions nested under one playlist. Does not move the request id.
     * @param playlistId Playlist the user unfolded.
     * @param cause User action that started the load, such as `unfold`.
     */
    void loadVersionsForPlaylistAsync(std::int64_t playlistId, const char *cause);

    /**
     * @brief True when that playlist's versions were already loaded to the last page.
     * @param playlistId Playlist in `nodes_`.
     * @return True when `versions_loaded` is set on that node.
     */
    bool versionsReady(std::int64_t playlistId) const;

    /**
     * @brief Registers this tree as the `PlaylistTreeBridge` singleton.
     */
    void registerQmlSingleton();

    /**
     * @brief Index of the playlist with this id, or -1.
     * @param playlistId Domain playlist id.
     * @return Index in `nodes_`.
     */
    [[nodiscard]] int findPlaylistIndex(std::int64_t playlistId) const;

    /**
     * @brief Index of the playlist with this name, or -1.
     * @param name Header name.
     * @return Index in `nodes_`.
     */
    [[nodiscard]] int findPlaylistIndexByName(const std::string &name) const;

    /**
     * @brief Assigns a stable model id when the node does not have one yet.
     * @param node Playlist about to enter `nodes_`.
     */
    void assignToken(PlaylistNode &node);

    /**
     * @brief Inserts one playlist at its alphabetic position.
     * @param node Header with an empty version list.
     */
    void insertPlaylist(PlaylistNode node);

    /**
     * @brief True when `left` sorts before `right` by name, then id.
     * @param left First playlist.
     * @param right Second playlist.
     * @return True when `left` belongs first.
     */
    [[nodiscard]] bool playlistNameBefore(const PlaylistNode &left, const PlaylistNode &right) const;

    /**
     * @brief Loads versions for the name written in `ExpandedPlaylist`.
     */
    void expandPlaylist();

    /**
     * @brief Clears the unfolded playlist without notifying the panel.
     */
    void clearExpanded();

    /**
     * @brief One change applied by `updatePlaylistCards`.
     */
    struct PlaylistCardUpdate {
        enum class Kind { Open, Images, Movies, Labels };
        Kind kind = Kind::Open; ///< Which card field changes.
        std::string name; ///< Playlist header name for `Open`.
        bool open = false; ///< New open flag for `Open`.
        std::int64_t projectId = -1; ///< Project whose stored thumbs fill `Images`.
        std::int64_t playlistId = 0; ///< Playlist whose version labels change.
        std::vector<std::string> labels; ///< Labels aligned with that playlist's elements.
        std::vector<std::pair<std::int64_t, std::string>> movies; ///< Version id and signed movie.
    };

    /**
     * @brief Inserts a page of playlist headers.
     *
     * Runs on the UI thread. A first page keeps versions already loaded on a playlist
     * that is still in the page. Drops the page when `requestId` is no longer current.
     * @param rows Playlist rows from the worker.
     * @param append False for the first page, which replaces the playlist list.
     * @param requestId Generation carried by the catalog mail.
     */
    void addPlaylistCards(
        std::vector<poco::Playlist> rows, bool append, std::uint64_t requestId);

    /**
     * @brief Inserts version cards under one playlist, in link order.
     *
     * Runs on the UI thread. Renames cards already stored when the new page repeats a name.
     * @param playlistId Playlist the page belongs to.
     * @param rows Version rows from the worker.
     */
    void addPlaylistCards(std::int64_t playlistId, std::vector<poco::VersionListElement> rows);

    /**
     * @brief Writes open, image, signed-movie, or label fields and notifies those rows.
     *
     * Runs on the UI thread.
     * @param update The field and the values to write.
     */
    void updatePlaylistCards(const PlaylistCardUpdate &update);

    /**
     * @brief Drops every playlist row where the TreeView is listening.
     *
     * Runs on the UI thread. Clears the signed-movie map with the rows.
     */
    void removePlaylistCards();

    /**
     * @brief Drops the version cards stored under one playlist.
     *
     * Runs on the UI thread. Does nothing when that playlist has left the tree.
     * @param playlistId Playlist whose versions are replaced.
     */
    void removePlaylistCards(std::int64_t playlistId);

    /**
     * @brief Stores the continuation cursor, then adds the playlist page.
     *
     * Drops a stale page before the cursor moves. Does not touch `nodes_`.
     * @param requestId Generation carried by the catalog mail.
     * @param append False for the first page, which replaces the playlist list.
     * @param payload Object with `rows` and optional `next_cursor` from the worker.
     */
    void updatePlaylistList(
        std::uint64_t requestId, bool append, const utility::JsonStore &payload);

    /**
     * @brief Drops a stale count, otherwise stores the total and refreshes the footer.
     * @param requestId Generation carried by the catalog mail.
     * @param payload JSON with a `playlists` integer.
     */
    void updatePlaylistFooter(std::uint64_t requestId, const utility::JsonStore &payload);

    /**
     * @brief Writes `loaded / total playlists` into the footer.
     */
    void refreshFooterValue();

    /**
     * @brief Clears the footer attribute text and the stored total.
     */
    void clearFooterValue();

    /**
     * @brief Parses one version page, then removes or adds that playlist's cards.
     *
     * Thumb and movie fetches stay on the caller.
     * @param playlistId Playlist the page belongs to.
     * @param append False for the first page, which replaces that playlist's versions.
     * @param payload Version rows from the worker.
     */
    void updateVersionsForPlaylist(
        std::int64_t playlistId, bool append, const utility::JsonStore &payload);

    /**
     * @brief How many playlist nodes are currently in the tree.
     * @return Node count.
     */
    std::size_t playlistNodeCount() const;

    /**
     * @brief Active search text for catalog loads, or empty when unfiltered.
     * @return `search_query_` when set, otherwise nullopt.
     */
    [[nodiscard]] std::optional<std::string> activeSearchQuery() const;

    plugin::StandardPlugin &panel_; ///< Panel actor. Attributes and loads go through it.
    PlaylistRowsModel rows_; ///< Tree the playlist `TreeView` reads.
    std::vector<PlaylistNode> nodes_; ///< Playlists in alphabetic order.
    RequestGeneration playlist_request_id_ =
        std::make_shared<std::atomic<std::uint64_t>>(0); ///< Drops stale playlist-name fetches and pages.
    std::optional<std::string> next_cursor_; ///< Continuation for the next name page. Empty when finished.
    bool more_incoming_ = false; ///< True while a load-more name page is still on the way.
    std::string search_query_; ///< Name tokens or one id. Empty means no Where on name/id. Spaces separate substrings that must all appear.
    int playlist_total_ = -1; ///< Server match count for the footer. -1 until the count arrives.
    std::map<std::int64_t, std::string>
        uploaded_movie_by_id_; ///< Signed movie URLs keyed by version id.
    module::StringAttribute *expanded_ = nullptr; ///< Playlist the user unfolded.
    module::BooleanAttribute *playlists_loaded_ = nullptr; ///< True once the current request has delivered a page.
    module::StringAttribute *load_more_playlists_ = nullptr; ///< QML bump that requests the next name page.
    module::StringAttribute *playlist_search_ = nullptr; ///< QML Enter on the result search bar.
    module::StringAttribute *footer_ = nullptr; ///< Footer text for the QML list.
    module::StringAttribute *open_playlist_ = nullptr; ///< JSON request from a double-click or the menu.
};

} // namespace xstudio::mikros_shotbrowser
