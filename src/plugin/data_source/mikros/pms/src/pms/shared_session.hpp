// SPDX-License-Identifier: Apache-2.0
/**
 * @file pms/shared_session.hpp
 * @brief Process-wide Session and RequestCache shared by Mikros plugins.
 */
#pragma once

#include "pms/session.hpp"
#include "pms/shotgrid/identity.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace pms {

/**
 * @brief Installs the info sink used by cache and ShotGrid traces.
 *
 * Call before the first `sharedSession()` use when traces should reach a host
 * logger. An empty function disables tracing. The sink is read on each log
 * line, so it may be set before or after the session is created.
 *
 * @param log Receives one message body (no `[mikros]` prefix).
 */
void setSharedInfoLog(std::function<void(std::string_view)> log);

/**
 * @brief Stores each new user refresh token.
 *
 * The sink runs on the worker that refreshed the token. It must not call back
 * into the session. An empty function disables it. It may be set before the
 * session exists.
 *
 * @param sink Receives the new refresh token.
 */
void setCredentialSink(std::function<void(const std::string &)> sink);

/**
 * @brief Subscribes to a change between nobody and a human session.
 *
 * Not called when a refresh token rotates. The listener runs on the worker
 * that changed the identity and must only post to its own actor.
 *
 * @param listener Receives `SignedIn` or `SignedOut`.
 */
void addIdentityListener(std::function<void(ShotGridIdentityChange)> listener);

/**
 * @brief Counts identity changes since process start.
 *
 * A screen that subscribes after a sign-in compares this value to see the
 * change it missed.
 * @return How many times the identity has crossed between nobody and a user.
 */
std::uint64_t identityGeneration();

/**
 * @brief Exchanges a browser session for a human ShotGrid token.
 * @param sessionToken `_session_id` from `/auth/landing`.
 * @return The human identity.
 * @throw Error When the backend is not ShotGrid, or ShotGrid rejects the session.
 */
ShotGridIdentity signInWithSessionToken(const std::string &sessionToken);

/**
 * @brief Resumes a human session from a stored refresh token.
 * @param refreshToken Refresh token saved at the previous sign-in.
 * @return The human identity.
 * @throw Error When the backend is not ShotGrid, or ShotGrid rejects the refresh token.
 */
ShotGridIdentity signInWithRefreshToken(const std::string &refreshToken);

/**
 * @brief Drops the human session. The next request has no token.
 *
 * Listeners run only when a human session was active.
 */
void signOut();

/**
 * @brief Returns who the shared backend will call as.
 * @return An empty identity when ShotGrid is not the active backend, or nobody is signed in.
 */
ShotGridIdentity identity();

/**
 * @brief Returns the process-wide session (schema + RequestCache).
 *
 * Backend comes from `MIKROS_PMS_BACKEND`. The request cache is one instance
 * for every plugin that links this shared library.
 *
 * @return Session bound to the shared cache.
 * @throw Error When ShotGrid is selected and an env var is missing, or the
 *     schema path cannot be loaded.
 */
Session &sharedSession();

} // namespace pms
