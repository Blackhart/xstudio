// SPDX-License-Identifier: Apache-2.0
/**
 * @file viewModel/sign_in.hpp
 * @brief Opens the sign-in window and applies the worker result on the actor.
 */
#pragma once

#include "model/session_store.hpp"

#include "xstudio/plugin_manager/plugin_base.hpp"
#include "xstudio/utility/json_store.hpp"

#include <QPointer>

#include <string>

namespace xstudio::mikros_shotgrid {

class LoginDialog;

/**
 * @brief View model of the ShotGrid menu entry.
 *
 * The HTTP runs on a detached thread. Preferences and the dialog are updated
 * when the actor receives the result.
 */
class SignIn {
  public:
    /**
     * @brief Binds the view model to the plugin actor.
     * @param panel Actor that receives worker mail and owns the preferences.
     */
    explicit SignIn(plugin::StandardPlugin &panel);

    /** @brief Installs the sink that stores each rotated refresh token. */
    void watchRefreshToken();

    /**
     * @brief Resumes a saved human session without opening the Autodesk page.
     *
     * Does nothing when the backend is not ShotGrid, so a fake launch does not
     * call ShotGrid or drop a saved token.
     */
    void restore();

    /** @brief Opens the Autodesk page on the Qt thread. */
    void openDialog();

    /**
     * @brief True when a human session is active.
     * @return True after a sign-in or a restored session.
     */
    bool signedIn() const { return signedIn_; }

    /**
     * @brief Exchanges one browser session on a worker.
     * @param sessionId `_session_id` from the dialog.
     */
    void submitSession(std::string sessionId);

    /** @brief Drops the human session on a worker. */
    void signOut();

    /**
     * @brief Applies a worker payload: preferences, label, and the dialog.
     * @param payload `ok`, `op`, `label`, `refresh_token`, `session_id`, `error`.
     */
    void applyResult(const utility::JsonStore &payload);

    /**
     * @brief Writes a refresh token produced while a request was in flight.
     * @param refreshToken New one-shot token. Empty is ignored.
     */
    void storeRefresh(const std::string &refreshToken);

  private:
    /**
     * @brief Shows a sign-in failure on the Qt thread.
     * @param status Error text.
     */
    void showError(const std::string &status);

    /** @brief Creates the window on the Qt thread when it does not exist yet. */
    void ensureDialog();

    plugin::StandardPlugin &panel_; ///< Actor used for preferences and worker mail.
    SessionStore store_;            ///< Refresh token and session id.
    std::string label_;             ///< HumanUser login. Empty when nobody is signed in.
    std::string sessionId_;         ///< Last `_session_id`, kept when a refresh omits it.
    bool signedIn_ = false;         ///< True when the human session is active.
    QPointer<LoginDialog> dialog_;  ///< Gui window. Null until the first Connexion.
};

} // namespace xstudio::mikros_shotgrid
