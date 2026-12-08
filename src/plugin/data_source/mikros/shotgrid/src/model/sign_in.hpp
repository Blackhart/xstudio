// SPDX-License-Identifier: Apache-2.0
/**
 * @file model/sign_in.hpp
 * @brief ShotGrid sign-in calls into the shared pms session.
 */
#pragma once

#include "pms/shotgrid/identity.hpp"

#include <string>

namespace xstudio::mikros_shotgrid::model {

/**
 * @brief Exchanges a browser `_session_id` for a human ShotGrid session.
 * @param sessionToken Cookie value from `/auth/landing`.
 * @return The human identity.
 * @throw pms::Error When ShotGrid rejects the session, or the backend is fake.
 */
pms::ShotGridIdentity signInWithSessionToken(const std::string &sessionToken);

/**
 * @brief Resumes a human session from a stored refresh token.
 * @param refreshToken Refresh token from the previous launch.
 * @return The human identity.
 * @throw pms::Error When ShotGrid rejects the refresh token, or the backend is fake.
 */
pms::ShotGridIdentity signInWithRefreshToken(const std::string &refreshToken);

/**
 * @brief Drops the human session. The next request has no token.
 * @throw pms::Error When the backend is fake.
 */
void signOut();

/**
 * @brief Returns who the shared backend will call as.
 * @return An empty identity when no human session is active.
 */
pms::ShotGridIdentity identity();

} // namespace xstudio::mikros_shotgrid::model
