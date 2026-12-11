// SPDX-License-Identifier: Apache-2.0
/**
 * @file mikros_shotbrowser.cpp
 * @brief Panel actor: construction, attributes, and the relay that delivers each page to its screen.
 */

#include "mikros_shotbrowser.hpp"
#include "utility/media.hpp"
#include "utility/thumbnails.hpp"
#include "viewModel/shot_browser.hpp"

#include "model/constants.hpp"

#include "pms/env.hpp"

#include "xstudio/atoms.hpp"
#include "xstudio/plugin_manager/plugin_factory.hpp"
#include "xstudio/session/session.hpp"
#include "xstudio/utility/helpers.hpp"

#include <caf/actor_registry.hpp>

#include <exception>
#include <filesystem>

namespace trace = xstudio::mikros_shotbrowser::log;

using namespace xstudio;
using namespace xstudio::mikros_shotbrowser;

namespace {

/**
 * @brief Appends one text setting as `key="value" key_origin=set|default`.
 * @param line Line under construction.
 * @param key Short field name.
 * @param setting Resolved value.
 */
void appendTextSetting(std::string &line, const char *key, const pms::TextSetting &setting) {
    line += std::string(key) + "=" + trace::quoted(setting.value) + " " + key + "_origin=" +
            (setting.set ? "set" : "default") + " ";
}

/**
 * @brief Appends one number setting as `key=value key_origin=set|default`.
 * @param line Line under construction.
 * @param key Short field name.
 * @param setting Resolved value.
 */
template <typename Setting>
void appendNumberSetting(std::string &line, const char *key, const Setting &setting) {
    line += std::string(key) + "=" + std::to_string(setting.value) + " " + key + "_origin=" +
            (setting.set ? "set" : "default") + " ";
}

/**
 * @brief Logs every Shot Browser setting and whether it came from the environment.
 */
void logSettings() {
    std::string line = "startup env ";
    appendTextSetting(line, "backend", pms::backend());
    appendNumberSetting(line, "cache_ttl_seconds", pms::cacheTtlSeconds());
    appendNumberSetting(line, "cache_bytes", pms::cacheMaxBytes());
    appendNumberSetting(line, "page_size", constants::pageSize());
    appendTextSetting(line, "schema_path", pms::schemaPath());
    appendTextSetting(line, "shotgrid_url", pms::shotGridUrl());
    appendTextSetting(line, "shotgrid_mapping", pms::shotGridMapping());
    if (!line.empty() && line.back() == ' ') {
        line.pop_back();
    }
    trace::info(line);
}

/**
 * @brief Logs every path the Shot Browser writes.
 */
void logWriteLocations() {
    const std::string preferences = utility::preference_path_context("PLUGIN");
    const std::filesystem::path root = thumb::thumbRoot();
    if (root.empty()) {
        trace::info(
            "startup writes preferences=" + trace::quoted(preferences) +
            " detail=\"thumbnail directory unavailable\"");
        return;
    }
    trace::info(
        "startup writes preferences=" + trace::quoted(preferences) + " thumbs=" +
        trace::quoted(root.string()));
}

} // namespace

MikrosShotBrowser::MikrosShotBrowser(
    caf::actor_config &cfg, const utility::JsonStore &init_settings)
    : plugin::StandardPlugin(cfg, "MikrosShotBrowserPlugin", init_settings) {

    thumb::clearCacheFolders(); ///< Previous run, before any reader opens a file.
    try {
        dal::initialize(); ///< The shot browser context exists before any screen reads it.
        shot_browser_ = std::make_unique<ShotBrowser>(*this);
        logSettings();       ///< Each environment variable, and whether it is set or default.
        logWriteLocations(); ///< Preferences file and thumbnail directory, resolved now.
    } catch (const std::exception &err) {
        // A missing SHOTGRID_MAPPING throws inside this constructor. Letting it
        // escape destroys the actor while it is already a broadcast subscriber.
        trace::report("session", "", err.what());
    }
    make_behavior(); ///< Sets the actor address the attributes already use.
    connect_to_ui();
    joinPreviewFocusEvents(); ///< Drop `preview` when the viewport leaves that playlist.
    register_ui_panel_qml(
        "Mikros Shot Browser",
        R"(
            import MikrosShotBrowser 1.0
            MikrosShotBrowserPanel {
                anchors.fill: parent
            }
        )",
        100.0f,
        "qrc:/mikros_shotbrowser_icons/mikros_shotbrowser.svg",
        5.0f);
}

MikrosShotBrowser::~MikrosShotBrowser() = default;

void MikrosShotBrowser::attribute_changed(
    const utility::Uuid &attr_uuid, const int role) {
    if (role != module::Attribute::Value) {
        plugin::StandardPlugin::attribute_changed(attr_uuid, role);
        return;
    }
    if (shot_browser_) {
        shot_browser_->attribute_changed(attr_uuid, role); ///< The screen that owns the attribute.
    }
    plugin::StandardPlugin::attribute_changed(attr_uuid, role);
}

void MikrosShotBrowser::joinPreviewFocusEvents() {
    auto global = system().registry().template get<caf::actor>(global_registry);
    if (!global) {
        return;
    }
    mail(session::session_atom_v)
        .request(global, caf::infinite)
        .then(
            [=](caf::actor session) {
                if (session) {
                    utility::join_event_group(this, session);
                }
            },
            [=](const caf::error &) {});
}

caf::message_handler MikrosShotBrowser::message_handler_extensions() {
    caf::message_handler preview_focus{
        [=](utility::event_atom,
            session::viewport_active_media_container_atom,
            const utility::UuidActor &viewed) {
            onPreviewViewportContainerChanged(*this, viewed);
        }};
    if (!shot_browser_) {
        return preview_focus;
    }
    return preview_focus.or_else(shot_browser_->message_handler_extensions());
}

XSTUDIO_PLUGIN_DECLARE_BEGIN()

XSTUDIO_REGISTER_PLUGIN(
    MikrosShotBrowser,
    MikrosShotBrowser::PLUGIN_UUID,
    MikrosShotBrowser,
    plugin_manager::PluginFlags::PF_DATA_SOURCE,
    true,
    Mikros,
    Mikros Shot Browser panel.,
    0.1.0)

XSTUDIO_PLUGIN_DECLARE_END()
