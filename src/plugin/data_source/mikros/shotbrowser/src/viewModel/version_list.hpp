// SPDX-License-Identifier: Apache-2.0
/**
 * @file viewModel/version_list.hpp
 * @brief Version list view model: catalog load, the card model, and open media.
 */
#pragma once

#include "utility/catalog.hpp"
#include "viewModel/version_card.hpp"
#include "viewModel/version_list_model.hpp"

using namespace xstudio;

#include <QAbstractListModel>
#include <QObject>

#include <caf/message_handler.hpp>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace xstudio::mikros_shotbrowser {

/**
 * @brief View model of the version catalog load and open action.
 *
 * Holds plain `VersionCard` objects. QML reads them through `cards`.
 */
class VersionList : public QObject {
    Q_OBJECT
    Q_PROPERTY(QAbstractListModel *cards READ cards CONSTANT)

  public:
    /**
     * @brief Publishes the empty version cards and the open-media attributes.
     * @param panel Panel actor. Attributes are created on it, and loads are spawned through it.
     */
    explicit VersionList(plugin::StandardPlugin &panel);

    /**
     * @brief Card model for the version `ListView`.
     * @return The model that indexes `versions_`.
     */
    [[nodiscard]] QAbstractListModel *cards();

    /**
     * @brief Loads the first version page when a project is selected.
     *
     * Does not clear the list; the panel calls `clearVersions` first when needed.
     * The request id always moves. Resets the continuation cursor. Parents are the
     * sequence, shot, and asset stored by the DAL. Applies `search_query_` when set.
     * Returns before the pages arrive.
     * @param cause User action that started the load, such as `shot` or `search`.
     */
    void loadVersionsAsync(const char *cause);

    /**
     * @brief Stores a name-or-id filter and loads the first matching page.
     *
     * Empty text clears the filter and loads the unfiltered list. Does not clear the
     * cards; the caller runs `clearVersions` first. Returns before the pages arrive.
     * @param text Exact id (one all-digit token) or name tokens. Spaces separate substrings that must all appear. Trimmed by the DAL.
     */
    void loadVersionsFromNameOrIdAsync(const std::string &text);

    /**
     * @brief Loads the next version page when the list still has a continuation cursor.
     *
     * No-op when there is no cursor, a more-page is already incoming, or no project is
     * selected. Keeps the current request id and the active search filter. Returns before
     * the page arrives.
     */
    void loadMoreVersionsAsync();

    /**
     * @brief Clears the cards and resets the list model.
     *
     * The request id, the cursor, and `more_incoming_` move on the caller thread.
     * The empty list is posted afterwards. The panel calls this before a reload, when
     * the project changes, or when the playlist tab is showing. Does not clear `search_query_`.
     */
    void clearVersions();

    /**
     * @brief Handles `version`, `version_count`, `version_thumbs`, and `version_transcoded`.
     * @return The handlers for those catalogs.
     */
    caf::message_handler message_handler_extensions();

    /**
     * @brief Starts a load-more, a search, or an open when QML writes the matching attribute.
     *
     * `LoadMoreVersions` starts the next page. `VersionSearch` clears then reloads
     * with the name-or-id filter. `OpenVersion` calls `open_version` with the value
     * of that write. `PreviewVersion` calls `preview_version` the same way.
     * Other attributes are ignored. The card list changes only through
     * `addVersionCards`, `updateVersionCards`, and `removeVersionCards`.
     * @param attr_uuid Attribute the panel changed.
     * @param role Role that changed. Only Value is a request.
     */
    void attribute_changed(const utility::Uuid &attr_uuid, int role);

  private:
    friend class VersionListModel;
    friend class VersionPageHandler;
    friend class VersionThumbHandler;
    friend class VersionTranscodedHandler;

    /**
     * @brief Parses a QML JSON open request, merges card paths, and calls `open_version`.
     *
     * `text` is the value of that attribute write.
     * @param text Attribute value: versionId, name, playlistName, frameRange.
     */
    void open_version(const std::string &text);

    /**
     * @brief Parses a QML JSON preview request, merges card paths, and calls `preview_version`.
     *
     * `text` is the value of that attribute write.
     * @param text Attribute value: versionId, name, frameRange.
     */
    void preview_version(const std::string &text);

    /**
     * @brief Applies local thumb URLs on matching cards and notifies those rows.
     * @param payload Array of `{versionId, image}` from the `version_thumbs` mail.
     */
    void applyCardImages(const utility::JsonStore &payload);

    /**
     * @brief Applies signed uploaded-movie URLs on matching cards and notifies those rows.
     * @param payload Array of `{versionId, uploadedMovie}` from the `version_transcoded` mail.
     */
    void applyCardTranscoded(const utility::JsonStore &payload);

    /**
     * @brief Publishes the list attributes and status styles.
     * @param panel Panel actor that owns the attributes.
     */
    void initQmlAttributes(plugin::StandardPlugin &panel);

    /**
     * @brief Which field `updateVersionCards` writes.
     */
    enum class VersionCardField { Image, UploadedMovie };

    /**
     * @brief Inserts cards that are not already in the list.
     *
     * Runs on the UI thread. Skips a version id already stored. Drops the page when
     * `requestId` is no longer current.
     * @param rows Page rows from the worker.
     * @param requestId Generation carried by the catalog mail.
     */
    void addVersionCards(std::vector<poco::VersionListElement> rows, std::uint64_t requestId);

    /**
     * @brief Writes one field on the matching cards and notifies those rows.
     *
     * Runs on the UI thread. An unknown id is skipped.
     * @param changes Version id and the new field value.
     * @param field Image or signed movie.
     */
    void updateVersionCards(
        std::vector<std::pair<std::int64_t, std::string>> changes, VersionCardField field);

    /**
     * @brief Drops every version card where the ListView is listening.
     *
     * Runs on the UI thread.
     */
    void removeVersionCards();

    /**
     * @brief Stores the continuation cursor, then adds the page cards.
     *
     * Drops a stale page before the cursor moves. Does not touch `versions_`.
     * @param requestId Generation carried by the catalog mail.
     * @param append Unused; merge by id is the update path. Kept for the catalog mail shape.
     * @param payload Object with `rows` and optional `next_cursor` from the worker.
     */
    void updateVersionList(
        std::uint64_t requestId, bool append, const utility::JsonStore &payload);

    /**
     * @brief Keeps only rows whose version id is not already in `versions_`.
     * @param rows Page rows from the worker.
     * @return Rows that still need a card.
     */
    [[nodiscard]] std::vector<poco::VersionListElement>
    findUnknownVersionRows(const std::vector<poco::VersionListElement> &rows) const;

    /**
     * @brief Resolves thumbnails for the given version ids and mails ready URLs.
     * @param projectId Project for the thumb cache path.
     * @param versionIds Ids of the new cards.
     */
    void scheduleVersionThumbs(std::int64_t projectId, std::vector<std::int64_t> versionIds);

    /**
     * @brief Checks local paths then batches signed URLs for rows that still need them.
     * @param projectId Project for the movie cache path.
     * @param rows New list rows that just became cards.
     */
    void scheduleVersionTranscoded(
        std::int64_t projectId, const std::vector<poco::VersionListElement> &rows);

    /**
     * @brief Moves this list onto the application thread.
     *
     * The version `ListView` listens there. A reset delivered later counts rows
     * that a page insert has already added.
     */
    void adoptUiThread();

    /**
     * @brief Posts `action` when this call is not on the thread that owns the list.
     * @param action Work that reads or changes `versions_` and `cards_`.
     * @return True when `action` was posted. The caller leaves the model untouched.
     */
    bool deferToUi(std::function<void()> action);

    /**
     * @brief Registers this list as the `VersionListBridge` singleton.
     */
    void registerQmlSingleton();

    /**
     * @brief Finds the card for `versionId`, or null when missing.
     * @param versionId Domain version id.
     * @return Matching card, or nullptr.
     */
    [[nodiscard]] VersionCard *findCard(std::int64_t versionId) const;

    /**
     * @brief Row of `versionId` in `versions_`, or -1 when missing.
     * @param versionId Domain version id.
     * @return Index for a `dataChanged` notice.
     */
    [[nodiscard]] int findCardRow(std::int64_t versionId) const;

    /**
     * @brief Drops a stale count, otherwise stores the total and refreshes the footer.
     * @param requestId Generation carried by the catalog mail.
     * @param payload JSON with a `versions` integer.
     */
    void updateVersionFooter(std::uint64_t requestId, const utility::JsonStore &payload);

    /**
     * @brief Writes `loaded / total versions` into the footer (debug load progress).
     */
    void refreshFooterValue();

    /**
     * @brief Clears the footer attribute text and the stored total.
     */
    void clearFooterValue();

    /**
     * @brief Sets `VersionsLoaded` to false (loading / cleared).
     */
    void clearVersionsLoadedFlag();

    /**
     * @brief Sets `VersionsLoaded` to true (page applied, including zero rows).
     */
    void markVersionsLoaded();

    /**
     * @brief Active search text for catalog loads, or empty when unfiltered.
     * @return `search_query_` when set, otherwise nullopt.
     */
    [[nodiscard]] std::optional<std::string> activeSearchQuery() const;

    plugin::StandardPlugin &panel_; ///< Panel actor. Attributes and loads go through it.
    VersionListModel cards_; ///< Rows the version `ListView` reads.
    std::vector<std::unique_ptr<VersionCard>> versions_; ///< Cards `cards_` indexes.
    RequestGeneration version_request_id_ =
        std::make_shared<std::atomic<std::uint64_t>>(0); ///< Drops stale version fetches and pages.
    std::optional<std::string> next_cursor_; ///< Continuation for the next page. Empty when finished.
    bool more_incoming_ = false; ///< True while a load-more page is still on the way.
    std::string search_query_; ///< Name tokens or one id. Empty means no Where on name/id. Spaces separate substrings that must all appear.
    module::StringAttribute *footer_ = nullptr; ///< Footer text for the QML list.
    int version_total_ = -1; ///< Server match count for the footer. -1 until the count arrives.
    module::BooleanAttribute *versions_loaded_ = nullptr; ///< True once the current request has delivered a page.
    module::StringAttribute *load_more_versions_ = nullptr; ///< QML bump that requests the next page.
    module::StringAttribute *version_search_ = nullptr; ///< QML Enter on the result search bar.
    module::StringAttribute *open_version_ = nullptr; ///< JSON request from a double-click or the menu.
    module::StringAttribute *preview_version_ = nullptr; ///< JSON request from a single-click preview.
};

} // namespace xstudio::mikros_shotbrowser
