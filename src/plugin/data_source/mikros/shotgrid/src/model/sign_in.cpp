// SPDX-License-Identifier: Apache-2.0
/**
 * @file model/sign_in.cpp
 * @brief Forwards sign-in to the process-wide ShotGrid session.
 */

#include "model/sign_in.hpp"

#include "pms/shared_session.hpp"

namespace xstudio::mikros_shotgrid::model {

pms::ShotGridIdentity signInWithSessionToken(const std::string &sessionToken) {
    return pms::signInWithSessionToken(sessionToken);
}

pms::ShotGridIdentity signInWithRefreshToken(const std::string &refreshToken) {
    return pms::signInWithRefreshToken(refreshToken);
}

void signOut() { pms::signOut(); }

pms::ShotGridIdentity identity() { return pms::identity(); }

} // namespace xstudio::mikros_shotgrid::model
