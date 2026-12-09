// SPDX-License-Identifier: Apache-2.0
/**
 * @file viewModel/version_list_model.hpp
 * @brief List model of the version cards the version screen shows.
 */
#pragma once

#include <QAbstractListModel>

namespace xstudio::mikros_shotbrowser {

class VersionList;

/**
 * @brief Rows of `VersionList::versions_` for the version `ListView`.
 *
 * A page inserts rows. A thumbnail or a signed movie updates one row. A clear
 * resets the model. The view keeps its scroll position across those signals.
 */
class VersionListModel : public QAbstractListModel {
    Q_OBJECT

  public:
    /**
     * @brief Binds the model to the list that owns the cards.
     * @param owner View model that holds `versions_`.
     */
    explicit VersionListModel(VersionList *owner);

    /**
     * @brief Starts a full rebuild. The owner clears `versions_` before `endReset`.
     */
    void beginReset();

    /** @brief Finishes a full rebuild started by `beginReset`. */
    void endReset();

    /**
     * @brief Announces rows that are about to be appended.
     * @param first First new row.
     * @param last Last new row, inclusive.
     */
    void beginInsert(int first, int last);

    /** @brief Finishes an insert started by `beginInsert`. */
    void endInsert();

    /**
     * @brief Tells the view that one card's image changed.
     * @param row Row in `versions_`.
     */
    void notifyImage(int row);

    /**
     * @brief Tells the view that one card's signed movie changed.
     * @param row Row in `versions_`.
     */
    void notifyUploadedMovie(int row);

    [[nodiscard]] int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    [[nodiscard]] QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

  private:
    enum Roles {
        NameRole = Qt::UserRole + 1,
        RowIdRole,
        ImageRole,
        AuthorRole,
        CreatedAtRole,
        FrameRangeRole,
        DescriptionRole,
        StepRole,
        StatusRole,
        ArtisticStatusRole,
        SitesRole,
        OpenNotesCountRole,
        SyncedToClientRole,
        FramesRole,
        MovieRole,
        UploadedMovieRole
    };

    /**
     * @brief Emits `dataChanged` for one role on one row.
     * @param row Row in `versions_`.
     * @param role Role that changed.
     */
    void notifyRole(int row, int role);

    VersionList *owner_ = nullptr; ///< Owns `versions_`.
};

} // namespace xstudio::mikros_shotbrowser
