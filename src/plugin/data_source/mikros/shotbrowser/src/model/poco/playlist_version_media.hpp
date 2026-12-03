// SPDX-License-Identifier: Apache-2.0
/**
 * @file model/poco/playlist_version_media.hpp
 * @brief Version row used to build one playlist in the playhead.
 */
#pragma once

#include <cstdint>
#include <string>

namespace xstudio::mikros_shotbrowser::poco {

/**
 * @brief One playlist version with the fields needed to spawn media.
 *
 * Card fields (author, status, description, notes) are absent. The signed
 * movie URL is fetched later, and only when `frames` and `movie` are not usable.
 */
struct PlaylistVersionMedia {
    std::int64_t id = 0;     ///< Domain version id, stamped on the media.
    std::string name;        ///< Media display name.
    std::string frame_range; ///< ShotGrid range used to build the sequence spec.
    std::string frames;      ///< Image-sequence path. Empty when none.
    std::string movie;       ///< On-disk movie path. Empty when none.
};

} // namespace xstudio::mikros_shotbrowser::poco
