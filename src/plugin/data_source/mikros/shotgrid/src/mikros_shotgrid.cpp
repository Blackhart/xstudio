// SPDX-License-Identifier: Apache-2.0
/**
 * @file mikros_shotgrid.cpp
 * @brief Registers ShotGrid → Connexion and forwards each click to SignIn.
 */

#include "mikros_shotgrid.hpp"

#include "viewModel/sign_in.hpp"

#include "xstudio/atoms.hpp"
#include "xstudio/plugin_manager/plugin_factory.hpp"

#include <caf/actor_registry.hpp>

using namespace xstudio;
using namespace xstudio::mikros_shotgrid;

MikrosShotGrid::MikrosShotGrid(
    caf::actor_config &cfg, const utility::JsonStore &init_settings)
    : plugin::StandardPlugin(cfg, "MikrosShotGrid", init_settings),
      sign_in_(std::make_unique<SignIn>(*this)) {
    make_behavior(); ///< The worker mail below needs this behavior in place.
    connect_to_ui();
    connexion_item_ = insert_menu_item("main menu bar", "Connexion", "ShotGrid", 0.0f);
    sign_out_item_ = insert_menu_item("main menu bar", "Déconnexion", "ShotGrid", 1.0f);
    set_submenu_position_in_parent("main menu bar", "ShotGrid", 40.0f);
    setMenuSignedIn(false); ///< Déconnexion stays grey until a human session exists.
    sign_in_->watchRefreshToken(); ///< Later rotations rewrite the saved refresh token.
    sign_in_->restore();           ///< A saved session skips the Autodesk page.
}

MikrosShotGrid::~MikrosShotGrid() = default;

caf::message_handler MikrosShotGrid::message_handler_extensions() {
    caf::message_handler session{
        [=](utility::event_atom, const std::string &name, const std::string &value) {
            if (!sign_in_) {
                return;
            }
            if (name == "shotgrid-session") {
                sign_in_->submitSession(value); ///< Cookie from the Autodesk page.
                return;
            }
            if (name == "shotgrid-refresh") {
                sign_in_->storeRefresh(value); ///< One-shot token replaced by ShotGrid.
            }
        }};
    caf::message_handler signOut{
        [=](utility::event_atom, const std::string &name) {
            if (sign_in_ && name == "shotgrid-sign-out") {
                sign_in_->signOut();
            }
        }};
    caf::message_handler result{
        [=](utility::event_atom, const std::string &name, const utility::JsonStore &payload) {
            if (sign_in_ && name == "shotgrid-result") {
                sign_in_->applyResult(payload);
                setMenuSignedIn(sign_in_->signedIn()); ///< Connexion greys once the user is in.
            }
        }};
    return session.or_else(signOut).or_else(result);
}

void MikrosShotGrid::menu_item_activated(
    const utility::JsonStore &menu_item_data, const std::string & /*user_data*/) {
    if (!sign_in_ || !menu_item_data.contains("uuid")) {
        return;
    }
    const utility::Uuid item = menu_item_data["uuid"].get<utility::Uuid>();
    if (item == connexion_item_) {
        sign_in_->openDialog(); ///< The page opens here. The window has no second button.
        return;
    }
    if (item == sign_out_item_ && sign_in_->signedIn()) {
        sign_in_->signOut();
    }
}

void MikrosShotGrid::setMenuSignedIn(bool signedIn) {
    caf::actor central;
    try {
        central = caf::event_based_actor::home_system().registry().template get<caf::actor>(
            global_ui_model_data_registry);
    } catch (const std::exception &) {
        return; ///< The menu bar is not up yet. The next result will grey the items.
    }
    const auto enable = [this, &central](const utility::Uuid &item, bool enabled) {
        utility::JsonStore data;
        data["uuid"] = item;
        data["menu_item_enabled"] = enabled;
        mail(
            ui::model_data::insert_or_update_menu_node_atom_v,
            std::string("main menu bar"),
            std::string("ShotGrid"),
            data,
            caf::actor_cast<caf::actor>(static_cast<caf::event_based_actor *>(this)))
            .send(central);
    };
    enable(connexion_item_, !signedIn);
    enable(sign_out_item_, signedIn);
}

XSTUDIO_PLUGIN_DECLARE_BEGIN()

XSTUDIO_REGISTER_PLUGIN(
    MikrosShotGrid,
    MikrosShotGrid::PLUGIN_UUID,
    MikrosShotGrid,
    plugin_manager::PluginFlags::PF_UTILITY,
    true,
    Mikros,
    Mikros ShotGrid sign-in.,
    0.1.0)

XSTUDIO_PLUGIN_DECLARE_END()
