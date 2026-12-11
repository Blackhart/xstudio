// SPDX-License-Identifier: Apache-2.0
/**
 * @file viewModel/sign_in.cpp
 * @brief Sign-in worker, preference writes, and the account dialog.
 */

#include "viewModel/sign_in.hpp"

#include "xstudio/utility/logging.hpp"

#include "model/sign_in.hpp"
#include "view/login_dialog.hpp"

#include "pms/env.hpp"
#include "pms/shared_session.hpp"

#include "xstudio/atoms.hpp"

#include <caf/actor_cast.hpp>
#include <caf/send.hpp>

#include <QApplication>
#include <QMetaObject>
#include <QString>
#include <QUrl>

#include <thread>
#include <utility>

namespace xstudio::mikros_shotgrid {
namespace {

/**
 * @brief Builds the worker payload for one identity.
 * @param op `session`, `restore`, or `sign-out`.
 * @param id Identity returned by pms.
 * @param sessionId Session id to keep when the identity has none.
 * @return JSON the actor applies on its own thread.
 */
utility::JsonStore successPayload(
    const char *op, const pms::ShotGridIdentity &id, const std::string &sessionId) {
    utility::JsonStore payload;
    payload["op"] = op;
    payload["ok"] = true;
    payload["label"] = id.label;
    payload["refresh_token"] = id.refresh_token;
    payload["session_id"] = id.session_id.empty() ? sessionId : id.session_id;
    return payload;
}

/**
 * @brief Builds the worker payload for a failed call.
 * @param op `session`, `restore`, or `sign-out`.
 * @param error Message shown in the dialog.
 * @return JSON the actor applies on its own thread.
 */
utility::JsonStore failurePayload(const char *op, const std::string &error) {
    utility::JsonStore payload;
    payload["op"] = op;
    payload["ok"] = false;
    payload["error"] = error;
    return payload;
}

/**
 * @brief Sends one result to the plugin actor.
 * @param actor Actor that applies the payload.
 * @param payload Worker result.
 */
void sendResult(const caf::actor &actor, utility::JsonStore payload) {
    anon_mail(utility::event_atom_v, std::string("shotgrid-result"), std::move(payload))
        .send(actor);
}

/**
 * @brief `/auth/renew` for the configured ShotGrid site.
 * @return The URL, or empty when `SHOTGRID_URL` is unset.
 */
QUrl signInUrl() {
    const pms::TextSetting site = pms::shotGridUrl();
    if (site.value.empty()) {
        return {};
    }
    std::string url = site.value;
    if (url.back() == '/') {
        url.pop_back(); ///< Avoid a double slash before `/auth/renew`.
    }
    return QUrl(QString::fromStdString(url + "/auth/renew?product=xstudio"));
}

} // namespace

SignIn::SignIn(plugin::StandardPlugin &panel) : panel_(panel) {}

void SignIn::watchRefreshToken() {
    const caf::actor actor =
        caf::actor_cast<caf::actor>(static_cast<caf::event_based_actor *>(&panel_));
    pms::setCredentialSink([actor](const std::string &refresh) {
        anon_mail(utility::event_atom_v, std::string("shotgrid-refresh"), refresh).send(actor);
    });
}

void SignIn::restore() {
    if (!pms::usesShotGrid()) {
        return; ///< Fake data does not resume a ShotGrid session.
    }
    const std::string refresh = store_.readRefresh(panel_);
    const std::string session = store_.readSession(panel_);
    sessionId_ = session;
    if (refresh.empty() && session.empty()) {
        return; ///< Nothing was saved. Nobody is signed in.
    }
    const caf::actor actor =
        caf::actor_cast<caf::actor>(static_cast<caf::event_based_actor *>(&panel_));
    std::thread([refresh, session, actor]() {
        if (!refresh.empty()) {
            try {
                const pms::ShotGridIdentity id = model::signInWithRefreshToken(refresh);
                sendResult(actor, successPayload("restore", id, session));
                return; ///< A live refresh token does not need the session cookie.
            } catch (const std::exception &) {
                ///< The refresh is spent. The session cookie is the second chance.
            }
        }
        if (!session.empty()) {
            try {
                const pms::ShotGridIdentity id = model::signInWithSessionToken(session);
                sendResult(actor, successPayload("restore", id, session));
                return;
            } catch (const std::exception &err) {
                sendResult(actor, failurePayload("restore", err.what()));
                return;
            }
        }
        sendResult(actor, failurePayload("restore", {})); ///< Refresh failed and no session remains.
    }).detach();
}

void SignIn::openDialog() {
    if (!qApp || signedIn_) {
        return; ///< Connexion is grey while a human session is active.
    }
    const QUrl url = signInUrl();
    QMetaObject::invokeMethod(
        qApp,
        [this, url]() {
            ensureDialog();
            if (dialog_) {
                dialog_->openSignIn(url); ///< The menu click is the only sign-in button.
            }
        },
        Qt::QueuedConnection);
}

void SignIn::submitSession(std::string sessionId) {
    const caf::actor actor =
        caf::actor_cast<caf::actor>(static_cast<caf::event_based_actor *>(&panel_));
    std::thread([sessionId = std::move(sessionId), actor]() {
        try {
            const pms::ShotGridIdentity id = model::signInWithSessionToken(sessionId);
            sendResult(actor, successPayload("session", id, sessionId));
        } catch (const std::exception &err) {
            sendResult(actor, failurePayload("session", err.what()));
        }
    }).detach();
}

void SignIn::signOut() {
    const caf::actor actor =
        caf::actor_cast<caf::actor>(static_cast<caf::event_based_actor *>(&panel_));
    std::thread([actor]() {
        try {
            model::signOut();
            utility::JsonStore payload;
            payload["op"] = "sign-out";
            payload["ok"] = true;
            sendResult(actor, std::move(payload));
        } catch (const std::exception &err) {
            sendResult(actor, failurePayload("sign-out", err.what()));
        }
    }).detach();
}

void SignIn::applyResult(const utility::JsonStore &payload) {
    const bool ok = payload.value("ok", false);
    const std::string op = payload.value("op", std::string());
    if (!ok) {
        const std::string error = payload.value("error", std::string());
        if (op == "restore") {
            signedIn_ = false;
            label_.clear();
            sessionId_.clear();
            store_.clear(panel_); ///< A rejected secret must not be tried on the next launch.
        }
        if (op == "session" || op == "sign-out") {
            showError(error); ///< A failed click must say why. A failed restore stays quiet.
        }
        return;
    }
    if (op == "sign-out") {
        signedIn_ = false;
        label_.clear();
        sessionId_.clear();
        store_.clear(panel_);
        spdlog::info("[mikros] ui sign-out catalog=shotgrid");
        return;
    }
    signedIn_ = true;
    label_ = payload.value("label", std::string());
    spdlog::info("[mikros] ui sign-in catalog=shotgrid user=\"{}\" cause={}", label_, op);
    const std::string refresh = payload.value("refresh_token", std::string());
    if (!refresh.empty()) {
        store_.writeRefresh(panel_, refresh); ///< The next launch uses this one-shot token.
    }
    const std::string session = payload.value("session_id", std::string());
    if (!session.empty()) {
        sessionId_ = session;
        store_.writeSession(panel_, session); ///< Kept for the day the refresh token expires.
    }
}

void SignIn::storeRefresh(const std::string &refreshToken) {
    if (refreshToken.empty()) {
        return;
    }
    store_.writeRefresh(panel_, refreshToken); ///< Rotation while xSTUDIO is open.
}

void SignIn::showError(const std::string &status) {
    if (!qApp) {
        return;
    }
    const QString text = QString::fromStdString(status);
    QMetaObject::invokeMethod(
        qApp,
        [this, text]() {
            ensureDialog();
            if (dialog_) {
                dialog_->showError(text);
            }
        },
        Qt::QueuedConnection);
}

void SignIn::ensureDialog() {
    if (dialog_) {
        return;
    }
    auto *window = new LoginDialog();
    dialog_ = window;
    const caf::actor actor =
        caf::actor_cast<caf::actor>(static_cast<caf::event_based_actor *>(&panel_));
    QObject::connect(
        window,
        &LoginDialog::sessionCaptured,
        window,
        [actor](const QString &sessionId) {
            anon_mail(
                utility::event_atom_v, std::string("shotgrid-session"), sessionId.toStdString())
                .send(actor);
        });
}

} // namespace xstudio::mikros_shotgrid
