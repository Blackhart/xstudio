// SPDX-License-Identifier: Apache-2.0
/**
 * @file mikros_shotgrid.hpp
 * @brief Menu actor for the ShotGrid user sign-in. No panel.
 */
#pragma once

#include "xstudio/plugin_manager/plugin_base.hpp"

#include <memory>

namespace xstudio::mikros_shotgrid {

class SignIn;

/**
 * @brief Plugin actor that adds ShotGrid → Connexion to the main menu bar.
 */
class MikrosShotGrid : public plugin::StandardPlugin {
  public:
    inline static const utility::Uuid PLUGIN_UUID =
        utility::Uuid("c4d8e1a7-5b32-4f6e-8c90-1a7d3e5f9b24");

    /**
     * @brief Creates the menu entry and resumes a saved human session.
     * @param cfg CAF actor config.
     * @param init_settings Plugin init JSON from xSTUDIO.
     */
    MikrosShotGrid(caf::actor_config &cfg, const utility::JsonStore &init_settings);

    /** @brief Drops the view model. The dialog closes with the Qt application. */
    ~MikrosShotGrid() override;

  private:
    /**
     * @brief Handles sign-in mail from the dialog and from the worker.
     * @return Handlers merged into the plugin behavior.
     */
    caf::message_handler message_handler_extensions() override;

    /**
     * @brief Opens the Autodesk page, or signs out, from the ShotGrid menu.
     * @param menu_item_data Menu node, including its uuid.
     * @param user_data Unused menu payload.
     */
    void menu_item_activated(
        const utility::JsonStore &menu_item_data, const std::string &user_data) override;

    /**
     * @brief Greys Connexion while a user is signed in, and Déconnexion otherwise.
     * @param signedIn True when the human session is active.
     */
    void setMenuSignedIn(bool signedIn);

    std::unique_ptr<SignIn> sign_in_; ///< Dialog, worker, and preferences.
    utility::Uuid connexion_item_;    ///< Menu uuid for ShotGrid → Connexion.
    utility::Uuid sign_out_item_;     ///< Menu uuid for ShotGrid → Déconnexion.
};

} // namespace xstudio::mikros_shotgrid
