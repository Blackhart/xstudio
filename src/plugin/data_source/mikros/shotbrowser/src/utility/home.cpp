// SPDX-License-Identifier: Apache-2.0
/**
 * @file utility/home.cpp
 * @brief Home directory shared by the thumbnail cache and the movie download.
 *
 * The Shot Browser deletes both folders at launch, so one run does not keep the previous run's files.
 */

#include "utility/home.hpp"

#include "model/log.hpp"
#include "utility/thumbnails.hpp"

#include <cstdlib>
#include <system_error>

namespace xstudio::mikros_shotbrowser::thumb {

namespace {

/**
 * @brief True when `root` is absent. An empty root counts as absent.
 * @param root Folder to test.
 * @return True when there is nothing left to delete.
 */
bool folderGone(const std::filesystem::path &root) {
    if (root.empty()) {
        return true;
    }
    std::error_code error;
    return !std::filesystem::exists(root, error);
}

/**
 * @brief Deletes one cache folder.
 * @param root Folder from `thumbRoot` or `movieRoot`. Empty means there is nothing to delete.
 */
void removeTree(const std::filesystem::path &root) {
    if (root.empty()) {
        return;
    }
    std::error_code error;
    std::filesystem::remove_all(root, error);
    if (!error || error == std::errc::no_such_file_or_directory) {
        return; ///< Missing already, including a child that disappeared during the walk.
    }
    if (folderGone(root)) {
        return;
    }
    log::info(
        "startup cache clear path=" + log::quoted(root.string()) + " detail=" +
        log::quoted(error.message()));
}

} // namespace

std::filesystem::path homeDirectory() {
    const char *home = std::getenv("HOME");
#ifdef _WIN32
    if (!home || home[0] == '\0') {
        home = std::getenv("USERPROFILE");
    }
#endif
    if (!home || home[0] == '\0') {
        return {};
    }
    return std::filesystem::path(home);
}

std::filesystem::path movieRoot() {
    const std::filesystem::path home = homeDirectory();
    if (home.empty()) {
        return {};
    }
    return home / "xStudio" / "mikros_shotbrowser" / "movies";
}

void clearCacheFolders() {
    const std::filesystem::path thumbs = thumbRoot();
    const std::filesystem::path movies = movieRoot();
    removeTree(thumbs); ///< Thumbnails downloaded for the version cards.
    removeTree(movies); ///< Movies downloaded when no local file exists.
    if (folderGone(thumbs) && folderGone(movies)) {
        log::info("startup cache cleared");
    }
}

} // namespace xstudio::mikros_shotbrowser::thumb
