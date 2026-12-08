// SPDX-License-Identifier: Apache-2.0
/**
 * @file view/login_dialog.hpp
 * @brief ShotGrid sign-in window: the Autodesk page, nothing else.
 */
#pragma once

#include <QByteArray>
#include <QDialog>
#include <QUrl>

class QLabel;
class QWebEngineView;

namespace xstudio::mikros_shotgrid {

/**
 * @brief Shows the Autodesk page that yields `_session_id`.
 *
 * The page runs in an in-memory profile. Closing it before `/auth/landing`
 * leaves the current session unchanged.
 */
class LoginDialog : public QDialog {
    Q_OBJECT

  public:
    /**
     * @brief Builds the page that fills the window.
     * @param parent Parent widget. Null keeps the dialog on top of the main window.
     */
    explicit LoginDialog(QWidget *parent = nullptr);

    /**
     * @brief Loads `/auth/renew` and raises the window.
     * @param url Absolute ShotGrid URL. Empty shows that `SHOTGRID_URL` is unset.
     */
    void openSignIn(const QUrl &url);

    /**
     * @brief Shows a sign-in failure and raises the window.
     * @param status Error text from the token exchange.
     */
    void showError(const QString &status);

  signals:
    /**
     * @brief Emitted once `/auth/landing` has a `_session_id` cookie.
     * @param sessionId Cookie value. Not logged.
     */
    void sessionCaptured(const QString &sessionId);

  private:
    /**
     * @brief Keeps the latest `_session_id` cookie.
     * @param name Cookie name.
     * @param value Cookie value.
     */
    void noteSessionCookie(const QByteArray &name, const QByteArray &value);

    /**
     * @brief Emits `sessionCaptured` when landing and the cookie are both known.
     * @param url URL the page just reached.
     */
    void noteUrl(const QUrl &url);

    QLabel *status_ = nullptr;      ///< Error text. Hidden while the page is showing.
    QWebEngineView *web_ = nullptr; ///< Autodesk page. Fills the window.
    QString sessionId_;             ///< Latest `_session_id`. Empty until the cookie arrives.
    bool delivered_ = false;        ///< True after this page already emitted the cookie.
};

} // namespace xstudio::mikros_shotgrid
