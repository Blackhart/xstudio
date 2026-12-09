// SPDX-License-Identifier: Apache-2.0
/**
 * @file utility/home.hpp
 * @brief Home directory shared by the thumbnail cache and the movie download.
 *
 * The Shot Browser deletes both folders at launch, so one run does not keep the previous run's files.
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
 * @brief Deletes the thumbnail and movie folders left by the previous run.
 *
 * Called at launch, before a reader opens a file.
 */
void clearCacheFolders();

} // namespace xstudio::mikros_shotbrowser::thumb
