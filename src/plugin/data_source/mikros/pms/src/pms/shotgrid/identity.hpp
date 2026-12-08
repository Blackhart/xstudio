// SPDX-License-Identifier: Apache-2.0
/**
 * @file pms/shotgrid/identity.hpp
 * @brief Who the shared ShotGrid backend is calling as.
 */
#pragma once

#include <string>

namespace pms {

/**
 * @brief Nobody, or the human session that is signed in.
 *
 * `refresh_token` and `session_id` are empty while nobody is signed in.
 * Callers that log this value must omit both secrets.
 */
struct ShotGridIdentity {
    bool user = false;         ///< True when a human session is active.
    std::string label;         ///< HumanUser login, or name. Empty when nobody is signed in.
    std::string refresh_token; ///< Latest one-shot refresh token. Empty when nobody is signed in.
    std::string session_id;    ///< Browser `_session_id`. Empty when nobody is signed in.
};

/**
 * @brief Crossing between nobody and a human session.
 *
 * A refresh-token rotation does not use this. Lists reload only on a real change
 * of who is signed in.
 */
enum class ShotGridIdentityChange {
    SignedIn,  ///< The human session is now active.
    SignedOut, ///< Nobody is signed in.
};

} // namespace pms
