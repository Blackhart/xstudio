// SPDX-License-Identifier: Apache-2.0
/**
 * @file model/session_store.cpp
 * @brief Preference-backed ShotGrid user session.
 */

#include "model/session_store.hpp"

#include "xstudio/global_store/global_store.hpp"

#include <exception>

namespace xstudio::mikros_shotgrid {
namespace {

const char *kRefreshPreference = "/plugin/utility/mikros_shotgrid/shotgrid_refresh_token";
const char *kSessionPreference = "/plugin/utility/mikros_shotgrid/shotgrid_session_id";

} // namespace

std::string SessionStore::readRefresh(plugin::StandardPlugin &panel) const {
    return read(panel, kRefreshPreference);
}

std::string SessionStore::readSession(plugin::StandardPlugin &panel) const {
    return read(panel, kSessionPreference);
}

void SessionStore::writeRefresh(
    plugin::StandardPlugin &panel, const std::string &refreshToken) const {
    write(panel, kRefreshPreference, refreshToken);
}

void SessionStore::writeSession(
    plugin::StandardPlugin &panel, const std::string &sessionId) const {
    write(panel, kSessionPreference, sessionId);
}

void SessionStore::clear(plugin::StandardPlugin &panel) const {
    writeRefresh(panel, {}); ///< The next launch must not reuse a rejected refresh token.
    writeSession(panel, {});
}

std::string SessionStore::read(plugin::StandardPlugin &panel, const char *path) const {
    try {
        global_store::GlobalStoreHelper preferences(panel.system());
        return preferences.value<std::string>(path);
    } catch (const std::exception &) {
        return {}; ///< A missing preference leaves nobody signed in.
    }
}

void SessionStore::write(
    plugin::StandardPlugin &panel, const char *path, const std::string &value) const {
    try {
        global_store::GlobalStoreHelper preferences(panel.system());
        preferences.set_value(value, path);
    } catch (const std::exception &) {
        ///< Read-only preferences keep the in-memory session for this launch only.
    }
}

} // namespace xstudio::mikros_shotgrid
