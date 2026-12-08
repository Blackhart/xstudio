// SPDX-License-Identifier: Apache-2.0
/**
 * @file view/login_dialog.cpp
 * @brief Autodesk sign-in page.
 */

#include "view/login_dialog.hpp"

#include <QLabel>
#include <QNetworkCookie>
#include <QUrl>
#include <QVBoxLayout>
#include <QWebEngineCookieStore>
#include <QWebEnginePage>
#include <QWebEngineProfile>
#include <QWebEngineView>

namespace xstudio::mikros_shotgrid {

LoginDialog::LoginDialog(QWidget *parent) : QDialog(parent) {
    setWindowTitle(QStringLiteral("Connexion ShotGrid"));
    resize(960, 720);

    status_ = new QLabel(this);
    status_->setWordWrap(true);
    status_->setMargin(16);
    status_->hide(); ///< The page fills the window until a sign-in fails.

    auto *profile = new QWebEngineProfile(this); ///< In-memory profile. No disk cookie jar.
    web_ = new QWebEngineView(this);
    web_->setPage(new QWebEnginePage(profile, web_));

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(status_);
    layout->addWidget(web_, 1);

    connect(
        profile->cookieStore(),
        &QWebEngineCookieStore::cookieAdded,
        this,
        [this](const QNetworkCookie &cookie) { noteSessionCookie(cookie.name(), cookie.value()); });
    connect(web_, &QWebEngineView::urlChanged, this, [this](const QUrl &url) { noteUrl(url); });
}

void LoginDialog::openSignIn(const QUrl &url) {
    delivered_ = false; ///< A new page may emit one cookie.
    sessionId_.clear();
    if (!url.isValid() || url.isEmpty()) {
        web_->hide();
        status_->setText(QStringLiteral("SHOTGRID_URL n'est pas défini."));
        status_->show();
        resize(480, 120);
    } else {
        status_->hide();
        web_->show();
        resize(960, 720); ///< The Autodesk page needs the full login form.
        web_->setUrl(url);
    }
    show();
    raise();
    activateWindow();
}

void LoginDialog::showError(const QString &status) {
    web_->hide();
    status_->setText(status);
    status_->show();
    resize(480, 140);
    show();
    raise();
    activateWindow();
}

void LoginDialog::noteSessionCookie(const QByteArray &name, const QByteArray &value) {
    if (name != "_session_id" || value.isEmpty()) {
        return;
    }
    sessionId_ = QString::fromUtf8(value); ///< Kept until landing. Not written to a log.
    noteUrl(web_->url());
}

void LoginDialog::noteUrl(const QUrl &url) {
    if (delivered_ || sessionId_.isEmpty()) {
        return;
    }
    if (!url.path().contains(QStringLiteral("/auth/landing"))) {
        return; ///< The cookie before landing is not a finished sign-in.
    }
    delivered_ = true;
    const QString sessionId = sessionId_;
    emit sessionCaptured(sessionId);
    close(); ///< The view model exchanges the cookie. Nobody is signed in until that succeeds.
}

} // namespace xstudio::mikros_shotgrid
