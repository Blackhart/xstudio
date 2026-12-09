// SPDX-License-Identifier: Apache-2.0
/**
 * @file utility/home.hpp
 * @brief Home directory shared by the thumbnail cache and the movie download.
 *
 * Quit deletes both folders and refuses further writes.
 */
#pragma once

#include <filesystem>

namespace xstudio::mikros_shotbrowser::thumb {

/**
 * @brief Home directory resolved at call time.
 * @return `HOME`, or `USERPROFILE` on Windows. Empty when neither is set.
 */
std::filesystem::path homeDirectory();

/**
 * @brief Directory that holds every downloaded movie.
 * @return `${HOME}/xStudio/mikros_shotbrowser/movies`, or empty when home is missing.
 */
std::filesystem::path movieRoot();

/**
 * @brief True once quit has closed the thumbnail and movie caches.
 * @return True when a writer must leave the cache untouched.
 */
bool cachesClosed();

/**
 * @brief Stops new cache writes and deletes the thumbnail and movie folders.
 */
void closeAndClearCaches();

} // namespace xstudio::mikros_shotbrowser::thumb
