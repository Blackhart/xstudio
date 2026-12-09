// SPDX-License-Identifier: Apache-2.0
/**
 * @file utility/home.cpp
 * @brief Home directory shared by the thumbnail cache and the movie download.
 *
 * Quit deletes both folders and refuses further writes.
 */

#include "utility/home.hpp"

#include "model/log.hpp"
#include "utility/thumbnails.hpp"

#include <atomic>
#include <cstdlib>
#include <system_error>

namespace xstudio::mikros_shotbrowser::thumb {

namespace {

std::atomic<bool> caches_closed{false}; ///< Set before the folders are deleted.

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
    std::error_code still_there;
    if (error && std::filesystem::exists(root, still_there)) {
        log::error("cache clear " + root.string() + " " + error.message());
    }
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

bool cachesClosed() { return caches_closed.load(std::memory_order_acquire); }

void closeAndClearCaches() {
    caches_closed.store(true, std::memory_order_release); ///< Block writes before the folders disappear.
    removeTree(thumbRoot()); ///< Thumbnails downloaded for the version cards.
    removeTree(movieRoot()); ///< Movies downloaded when no local file exists.
    log::info("cleared thumbnail and movie caches");
}

} // namespace xstudio::mikros_shotbrowser::thumb
