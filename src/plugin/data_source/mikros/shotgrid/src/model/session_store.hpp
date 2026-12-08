// SPDX-License-Identifier: Apache-2.0
/**
 * @file model/session_store.hpp
 * @brief Preference store for the ShotGrid user refresh token and session id.
 */
#pragma once

#include "xstudio/plugin_manager/plugin_base.hpp"

#include <string>

namespace xstudio::mikros_shotgrid {

/**
 * @brief Reads and writes the two secrets that resume a human session.
 *
 * The password is never stored. Empty values mean nobody is signed in.
 */
class SessionStore {
  public:
    /**
     * @brief Reads the saved refresh token.
     * @param panel Actor whose system holds the global store.
     * @return The token, or empty when the preference is missing.
     */
    std::string readRefresh(plugin::StandardPlugin &panel) const;

    /**
     * @brief Reads the saved `_session_id`.
     * @param panel Actor whose system holds the global store.
     * @return The session id, or empty when the preference is missing.
     */
    std::string readSession(plugin::StandardPlugin &panel) const;

    /**
     * @brief Writes the latest refresh token.
     * @param panel Actor whose system holds the global store.
     * @param refreshToken New one-shot refresh token.
     */
    void writeRefresh(plugin::StandardPlugin &panel, const std::string &refreshToken) const;

    /**
     * @brief Writes the browser session id.
     * @param panel Actor whose system holds the global store.
     * @param sessionId `_session_id` cookie.
     */
    void writeSession(plugin::StandardPlugin &panel, const std::string &sessionId) const;

    /**
     * @brief Clears both secrets so the next launch stays signed out.
     * @param panel Actor whose system holds the global store.
     */
    void clear(plugin::StandardPlugin &panel) const;

  private:
    /**
     * @brief Reads one string preference.
     * @param panel Actor whose system holds the global store.
     * @param path Preference path.
     * @return The saved text, or empty when the path cannot be read.
     */
    std::string read(plugin::StandardPlugin &panel, const char *path) const;

    /**
     * @brief Writes one string preference.
     * @param panel Actor whose system holds the global store.
     * @param path Preference path.
     * @param value Text to store.
     */
    void write(plugin::StandardPlugin &panel, const char *path, const std::string &value) const;
};

} // namespace xstudio::mikros_shotgrid
