// SPDX-License-Identifier: Apache-2.0
/**
 * @file viewModel/playlist_rows_model.cpp
 * @brief Exposes playlist nodes as a tree of headers and version children.
 */

#include "viewModel/playlist_rows_model.hpp"

#include "viewModel/playlist_tree.hpp"

#include <QString>

namespace xstudio::mikros_shotbrowser {

namespace {

/**
 * @brief QML string for one `std::string` field.
 * @param text Stored field.
 * @return The same text for a role.
 */
QString roleText(const std::string &text) { return QString::fromStdString(text); }

/**
 * @brief Packs a playlist token. The low bit stays clear.
 * @param token Stable id from `issueToken`.
 * @return Internal id for a root row.
 */
quintptr packPlaylist(quintptr token) { return token << 1; }

/**
 * @brief Packs a version under a playlist token.
 * @param token Stable id of the parent playlist.
 * @param versionIndex Index in that playlist's `versions`.
 * @return Internal id for a child row.
 */
quintptr packVersion(quintptr token, int versionIndex) {
    return (token << 1) | 1u | (quintptr(versionIndex) << 32);
}

/**
 * @brief True when the packed id names a version.
 * @param id Internal id.
 * @return True for a child row.
 */
bool packedIsVersion(quintptr id) { return (id & 1u) != 0u; }

/**
 * @brief Playlist token stored in a packed id.
 * @param id Internal id.
 * @return Token passed to `playlistIndexForToken`.
 */
quintptr packedToken(quintptr id) { return (id >> 1) & 0x7FFFFFFFu; }

/**
 * @brief Version index stored in a packed id.
 * @param id Internal id of a version row.
 * @return Index in `versions`.
 */
int packedVersionIndex(quintptr id) { return int(id >> 32); }

} // namespace

PlaylistRowsModel::PlaylistRowsModel(PlaylistTree *owner)
    : QAbstractItemModel(owner), owner_(owner) {}

quintptr PlaylistRowsModel::issueToken() { return next_token_++; }

void PlaylistRowsModel::beginReset() { beginResetModel(); }

void PlaylistRowsModel::endReset() {
    rebuildTokenIndex(); ///< Rows inserted by the reset must resolve before the view asks.
    endResetModel();
}

void PlaylistRowsModel::beginInsert(const QModelIndex &parent, int first, int last) {
    beginInsertRows(parent, first, last);
}

void PlaylistRowsModel::endInsert() {
    rebuildTokenIndex(); ///< A playlist inserted in the middle shifts the indexes after it.
    endInsertRows();
}

void PlaylistRowsModel::beginRemove(const QModelIndex &parent, int first, int last) {
    beginRemoveRows(parent, first, last);
}

void PlaylistRowsModel::endRemove() {
    rebuildTokenIndex(); ///< Removed playlists must leave the map before the view reads again.
    endRemoveRows();
}

void PlaylistRowsModel::notifyIndex(const QModelIndex &changed, const QList<int> &roles) {
    if (!changed.isValid()) {
        return;
    }
    emit dataChanged(changed, changed, roles);
}

void PlaylistRowsModel::rebuildTokenIndex() {
    token_to_index_.clear();
    if (!owner_) {
        return;
    }
    token_to_index_.reserve(owner_->nodes_.size());
    for (int index = 0; index < static_cast<int>(owner_->nodes_.size()); ++index) {
        const quintptr token = owner_->nodes_[static_cast<std::size_t>(index)].token;
        if (token != 0) {
            token_to_index_.emplace(token, index);
        }
    }
}

int PlaylistRowsModel::playlistIndexForToken(quintptr token) const {
    const auto found = token_to_index_.find(token);
    if (found == token_to_index_.end()) {
        return -1;
    }
    return found->second; ///< A later insert updates the map; the token stays put.
}

QModelIndex PlaylistRowsModel::playlistIndex(int playlistIndex) const {
    return index(playlistIndex, 0, QModelIndex());
}

QModelIndex PlaylistRowsModel::versionIndex(int playlistIndex, int versionIndex) const {
    return index(versionIndex, 0, this->playlistIndex(playlistIndex));
}

QModelIndex PlaylistRowsModel::index(int row, int column, const QModelIndex &parent) const {
    if (!owner_ || column != 0 || row < 0) {
        return {};
    }
    if (!parent.isValid()) {
        if (row >= static_cast<int>(owner_->nodes_.size())) {
            return {};
        }
        const quintptr token = owner_->nodes_[static_cast<std::size_t>(row)].token;
        if (token == 0) {
            return {}; ///< A node enters the vector only after `issueToken`.
        }
        return createIndex(row, 0, packPlaylist(token));
    }
    if (packedIsVersion(parent.internalId())) {
        return {}; ///< Versions have no children.
    }
    const int playlistIndex = playlistIndexForToken(packedToken(parent.internalId()));
    if (playlistIndex < 0 || playlistIndex >= static_cast<int>(owner_->nodes_.size())) {
        return {};
    }
    const PlaylistNode &node = owner_->nodes_[static_cast<std::size_t>(playlistIndex)];
    if (node.token == 0 || row >= static_cast<int>(node.versions.size())) {
        return {}; ///< A missing token must not become a persistent-index pointer.
    }
    return createIndex(row, 0, packVersion(node.token, row));
}

QModelIndex PlaylistRowsModel::parent(const QModelIndex &child) const {
    if (!child.isValid() || !packedIsVersion(child.internalId())) {
        return {};
    }
    const int playlistIndex = playlistIndexForToken(packedToken(child.internalId()));
    if (playlistIndex < 0) {
        return {};
    }
    const quintptr token = owner_->nodes_[static_cast<std::size_t>(playlistIndex)].token;
    return createIndex(playlistIndex, 0, packPlaylist(token));
}

int PlaylistRowsModel::rowCount(const QModelIndex &parent) const {
    if (!owner_) {
        return 0;
    }
    if (!parent.isValid()) {
        return static_cast<int>(owner_->nodes_.size());
    }
    if (packedIsVersion(parent.internalId())) {
        return 0;
    }
    const int playlistIndex = playlistIndexForToken(packedToken(parent.internalId()));
    if (playlistIndex < 0 || playlistIndex >= static_cast<int>(owner_->nodes_.size())) {
        return 0;
    }
    return static_cast<int>(owner_->nodes_[static_cast<std::size_t>(playlistIndex)].versions.size());
}

int PlaylistRowsModel::columnCount(const QModelIndex &) const { return 1; }

bool PlaylistRowsModel::hasChildren(const QModelIndex &parent) const {
    if (!owner_) {
        return false;
    }
    if (!parent.isValid()) {
        return !owner_->nodes_.empty();
    }
    if (packedIsVersion(parent.internalId())) {
        return false;
    }
    const int playlistIndex = playlistIndexForToken(packedToken(parent.internalId()));
    if (playlistIndex < 0 || playlistIndex >= static_cast<int>(owner_->nodes_.size())) {
        return false;
    }
    // versionCount alone makes Qt build child indexes before any version row exists.
    return !owner_->nodes_[static_cast<std::size_t>(playlistIndex)].versions.empty();
}

QVariant PlaylistRowsModel::data(const QModelIndex &index, int role) const {
    if (!owner_ || !index.isValid()) {
        return {};
    }
    const int playlistIndex = playlistIndexForToken(packedToken(index.internalId()));
    if (playlistIndex < 0 || playlistIndex >= static_cast<int>(owner_->nodes_.size())) {
        return {};
    }
    const PlaylistNode &node = owner_->nodes_[static_cast<std::size_t>(playlistIndex)];
    if (!packedIsVersion(index.internalId())) {
        const PlaylistCard &header = node.header;
        switch (role) {
        case Qt::DisplayRole:
        case NameRole:
            return roleText(header.name());
        case KindRole:
            return QStringLiteral("playlist");
        case RowIdRole:
            return static_cast<double>(header.id());
        case IsParentRole:
            return header.versionCount() > 0;
        case OpenRole:
            return node.open;
        case VersionCountRole:
            return static_cast<int>(header.versionCount());
        case OpenNotesCountRole:
            return static_cast<int>(header.openNotesCount());
        case DepartmentsRole:
            return roleText(header.departments());
        case CreatedAtRole:
            return roleText(header.createdAt());
        case CategoryRole:
            return roleText(header.category());
        case AuthorRole:
            return roleText(header.author());
        case ImageRole:
        case FrameRangeRole:
        case DescriptionRole:
        case StepRole:
        case StatusRole:
        case ArtisticStatusRole:
        case SitesRole:
        case FramesRole:
        case MovieRole:
        case UploadedMovieRole:
            return QString();
        case SyncedToClientRole:
            return false;
        default:
            return {};
        }
    }
    const int versionIndex = packedVersionIndex(index.internalId());
    if (versionIndex < 0 || versionIndex >= static_cast<int>(node.versions.size())) {
        return {};
    }
    const VersionCard &card = node.versions[static_cast<std::size_t>(versionIndex)];
    switch (role) {
    case Qt::DisplayRole:
    case NameRole:
        return roleText(card.name());
    case KindRole:
        return QStringLiteral("version");
    case RowIdRole:
        return static_cast<double>(card.id());
    case IsParentRole:
    case OpenRole:
        return false;
    case VersionCountRole:
        return 0;
    case OpenNotesCountRole:
        return static_cast<int>(card.openNotesCount());
    case DepartmentsRole:
    case CategoryRole:
        return QString();
    case CreatedAtRole:
        return roleText(card.createdAt());
    case AuthorRole:
        return roleText(card.author());
    case ImageRole:
        return roleText(card.image());
    case FrameRangeRole:
        return roleText(card.frameRange());
    case DescriptionRole:
        return roleText(card.description());
    case StepRole:
        return roleText(card.step());
    case StatusRole:
        return roleText(card.status());
    case ArtisticStatusRole:
        return roleText(card.artisticStatus());
    case SitesRole:
        return roleText(card.sites());
    case SyncedToClientRole:
        return card.syncedToClient();
    case FramesRole:
        return roleText(card.frames());
    case MovieRole:
        return roleText(card.movie());
    case UploadedMovieRole:
        return roleText(card.uploadedMovie());
    default:
        return {};
    }
}

QHash<int, QByteArray> PlaylistRowsModel::roleNames() const {
    return {
        {Qt::DisplayRole, "display"},
        {KindRole, "kind"},
        {NameRole, "name"},
        {RowIdRole, "rowId"},
        {IsParentRole, "isParent"},
        {OpenRole, "open"},
        {VersionCountRole, "versionCount"},
        {OpenNotesCountRole, "openNotesCount"},
        {DepartmentsRole, "departments"},
        {CreatedAtRole, "createdAt"},
        {CategoryRole, "category"},
        {AuthorRole, "author"},
        {ImageRole, "image"},
        {FrameRangeRole, "frameRange"},
        {DescriptionRole, "description"},
        {StepRole, "step"},
        {StatusRole, "status"},
        {ArtisticStatusRole, "artisticStatus"},
        {SitesRole, "sites"},
        {SyncedToClientRole, "syncedToClient"},
        {FramesRole, "frames"},
        {MovieRole, "movie"},
        {UploadedMovieRole, "uploadedMovie"}};
}

} // namespace xstudio::mikros_shotbrowser
