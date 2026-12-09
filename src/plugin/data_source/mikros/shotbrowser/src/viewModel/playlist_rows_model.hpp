// SPDX-License-Identifier: Apache-2.0
/**
 * @file viewModel/playlist_rows_model.hpp
 * @brief Tree model of playlist headers and the versions stored under each one.
 */
#pragma once

#include <QAbstractItemModel>

#include <unordered_map>

namespace xstudio::mikros_shotbrowser {

class PlaylistTree;
struct PlaylistNode;

/**
 * @brief Rows of `PlaylistTree::nodes_` for the playlist `TreeView`.
 *
 * A playlist is a root row. Its versions are children, loaded or not. The view
 * hides children until the row is expanded. Insert and `dataChanged` address the
 * parent index, so the scroll position of other branches stays put.
 */
class PlaylistRowsModel : public QAbstractItemModel {
    Q_OBJECT

  public:
    enum Roles {
        KindRole = Qt::UserRole + 1,
        NameRole,
        RowIdRole,
        IsParentRole,
        OpenRole,
        VersionCountRole,
        OpenNotesCountRole,
        DepartmentsRole,
        CreatedAtRole,
        CategoryRole,
        AuthorRole,
        ImageRole,
        FrameRangeRole,
        DescriptionRole,
        StepRole,
        StatusRole,
        ArtisticStatusRole,
        SitesRole,
        SyncedToClientRole,
        FramesRole,
        MovieRole,
        UploadedMovieRole
    };

    /**
     * @brief Binds the model to the tree that owns the nodes.
     * @param owner View model that holds `nodes_`.
     */
    explicit PlaylistRowsModel(PlaylistTree *owner);

    /**
     * @brief Stable id for one playlist node. Zero means the node has none yet.
     * @return The next token. Each call returns a new value.
     */
    [[nodiscard]] quintptr issueToken();

    /** @brief Starts a full rebuild. The owner replaces `nodes_` before `endReset`. */
    void beginReset();

    /** @brief Finishes a full rebuild started by `beginReset`. */
    void endReset();

    /**
     * @brief Announces rows that are about to appear under `parent`.
     * @param parent Playlist index, or invalid for a root playlist.
     * @param first First new row under `parent`.
     * @param last Last new row under `parent`, inclusive.
     */
    void beginInsert(const QModelIndex &parent, int first, int last);

    /** @brief Finishes an insert started by `beginInsert`. */
    void endInsert();

    /**
     * @brief Announces rows that are about to disappear under `parent`.
     * @param parent Playlist index, or invalid for a root playlist.
     * @param first First row to drop under `parent`.
     * @param last Last row to drop under `parent`, inclusive.
     */
    void beginRemove(const QModelIndex &parent, int first, int last);

    /** @brief Finishes a removal started by `beginRemove`. */
    void endRemove();

    /**
     * @brief Tells the view that one index's roles changed.
     * @param changed Playlist or version index.
     * @param roles Roles to read again.
     */
    void notifyIndex(const QModelIndex &changed, const QList<int> &roles);

    /**
     * @brief Model index of one playlist.
     * @param playlistIndex Index in `nodes_`.
     * @return Root index, or invalid when `playlistIndex` is out of range.
     */
    [[nodiscard]] QModelIndex playlistIndex(int playlistIndex) const;

    /**
     * @brief Model index of one version under a playlist.
     * @param playlistIndex Index in `nodes_`.
     * @param versionIndex Index in that node's `versions`.
     * @return Child index, or invalid when either index is out of range.
     */
    [[nodiscard]] QModelIndex versionIndex(int playlistIndex, int versionIndex) const;

    [[nodiscard]] QModelIndex
    index(int row, int column, const QModelIndex &parent = QModelIndex()) const override;
    [[nodiscard]] QModelIndex parent(const QModelIndex &child) const override;
    [[nodiscard]] int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    [[nodiscard]] int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    [[nodiscard]] QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;
    [[nodiscard]] bool hasChildren(const QModelIndex &parent = QModelIndex()) const override;

  private:
    /**
     * @brief Index in `nodes_` for a stable token, or -1.
     * @param token Value from `issueToken`.
     * @return Current position of that playlist.
     */
    [[nodiscard]] int playlistIndexForToken(quintptr token) const;

    /**
     * @brief Refreshes the token map after `nodes_` changes.
     *
     * A scroll asks for `parent` and `data` on every new row. The map keeps that lookup
     * off the playlist count.
     */
    void rebuildTokenIndex();

    PlaylistTree *owner_ = nullptr; ///< Owns `nodes_`.
    quintptr next_token_ = 1; ///< Next stable id. Zero stays unused so an unset node is obvious.
    std::unordered_map<quintptr, int> token_to_index_; ///< Token to the current index in `nodes_`.
};

} // namespace xstudio::mikros_shotbrowser
