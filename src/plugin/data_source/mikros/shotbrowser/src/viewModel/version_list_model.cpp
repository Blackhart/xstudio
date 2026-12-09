// SPDX-License-Identifier: Apache-2.0
/**
 * @file viewModel/version_list_model.cpp
 * @brief Exposes version cards to QML one role at a time.
 */

#include "viewModel/version_list_model.hpp"

#include "viewModel/version_list.hpp"

#include <QString>

namespace xstudio::mikros_shotbrowser {

VersionListModel::VersionListModel(VersionList *owner) : QAbstractListModel(owner), owner_(owner) {}

void VersionListModel::beginReset() { beginResetModel(); }

void VersionListModel::endReset() { endResetModel(); }

void VersionListModel::beginInsert(int first, int last) {
    beginInsertRows(QModelIndex(), first, last);
}

void VersionListModel::endInsert() { endInsertRows(); }

void VersionListModel::notifyImage(int row) { notifyRole(row, ImageRole); }

void VersionListModel::notifyUploadedMovie(int row) { notifyRole(row, UploadedMovieRole); }

void VersionListModel::notifyRole(int row, int role) {
    const QModelIndex changed = index(row);
    emit dataChanged(changed, changed, {role});
}

int VersionListModel::rowCount(const QModelIndex &parent) const {
    if (parent.isValid() || !owner_) {
        return 0;
    }
    return static_cast<int>(owner_->versions_.size());
}

QVariant VersionListModel::data(const QModelIndex &index, int role) const {
    if (!owner_ || !index.isValid() || index.row() < 0 ||
        index.row() >= static_cast<int>(owner_->versions_.size())) {
        return {};
    }
    const VersionCard &card = *owner_->versions_[static_cast<std::size_t>(index.row())];
    switch (role) {
    case Qt::DisplayRole:
    case NameRole:
        return QString::fromStdString(card.name());
    case RowIdRole:
        return static_cast<double>(card.id()); ///< QML has no int64 property.
    case ImageRole:
        return QString::fromStdString(card.image());
    case AuthorRole:
        return QString::fromStdString(card.author());
    case CreatedAtRole:
        return QString::fromStdString(card.createdAt());
    case FrameRangeRole:
        return QString::fromStdString(card.frameRange());
    case DescriptionRole:
        return QString::fromStdString(card.description());
    case StepRole:
        return QString::fromStdString(card.step());
    case StatusRole:
        return QString::fromStdString(card.status());
    case ArtisticStatusRole:
        return QString::fromStdString(card.artisticStatus());
    case SitesRole:
        return QString::fromStdString(card.sites());
    case OpenNotesCountRole:
        return static_cast<int>(card.openNotesCount());
    case SyncedToClientRole:
        return card.syncedToClient();
    case FramesRole:
        return QString::fromStdString(card.frames());
    case MovieRole:
        return QString::fromStdString(card.movie());
    case UploadedMovieRole:
        return QString::fromStdString(card.uploadedMovie());
    default:
        return {};
    }
}

QHash<int, QByteArray> VersionListModel::roleNames() const {
    return {
        {Qt::DisplayRole, "display"},
        {NameRole, "name"},
        {RowIdRole, "rowId"},
        {ImageRole, "image"},
        {AuthorRole, "author"},
        {CreatedAtRole, "createdAt"},
        {FrameRangeRole, "frameRange"},
        {DescriptionRole, "description"},
        {StepRole, "step"},
        {StatusRole, "status"},
        {ArtisticStatusRole, "artisticStatus"},
        {SitesRole, "sites"},
        {OpenNotesCountRole, "openNotesCount"},
        {SyncedToClientRole, "syncedToClient"},
        {FramesRole, "frames"},
        {MovieRole, "movie"},
        {UploadedMovieRole, "uploadedMovie"}};
}

} // namespace xstudio::mikros_shotbrowser
