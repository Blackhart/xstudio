// SPDX-License-Identifier: Apache-2.0
/**
 * @file viewModel/version_sort.cpp
 * @brief Version sort attribute and DAL selection.
 */

#include "viewModel/version_sort.hpp"

#include "model/dal/dal.hpp"
#include "model/log.hpp"

#include "pms/sort.hpp"

#include <nlohmann/json.hpp>

#include <cstring>
#include <string>

namespace xstudio::mikros_shotbrowser {
namespace {

const char *kAttrsGroup = "mikros_shotbrowser_attributes";

/**
 * @brief Menu label of one sort entity.
 * @param entity Domain entity name. The pointer stays valid.
 * @return Title case label, or `entity` when it is unknown.
 */
const char *entityLabel(const char *entity) {
    if (std::strcmp(entity, "version") == 0) {
        return "Version";
    }
    if (std::strcmp(entity, "shot") == 0) {
        return "Shot";
    }
    if (std::strcmp(entity, "asset") == 0) {
        return "Asset";
    }
    if (std::strcmp(entity, "sequence") == 0) {
        return "Sequence";
    }
    return entity; ///< Unknown entity keeps its key.
}

/**
 * @brief JSON object the menu reads and writes.
 * @param sort Stored order.
 * @return `{entity, key, direction}` with direction `asc` or `desc`.
 */
nlohmann::json sortJson(const pms::Sort &sort) {
    return {
        {"entity", sort.entity},
        {"key", sort.key},
        {"direction", sort.descending ? "desc" : "asc"}};
}

} // namespace

VersionSort::VersionSort(plugin::StandardPlugin &panel) : QObject(nullptr), panel_(panel) {
    initQmlAttributes(panel);
    publishSortFields();
    publishSort(); ///< The menu opens on version.id ascending.
}

void VersionSort::initQmlAttributes(plugin::StandardPlugin &panel) {
    version_sort_ = panel.add_json_attribute(
        "VersionSort", "VersionSort", utility::JsonStore(sortJson(pms::defaultVersionSort())));
    version_sort_->expose_in_ui_attrs_group(kAttrsGroup);
    sort_fields_ =
        panel.add_json_attribute("VersionSortFields", "VersionSortFields", nlohmann::json::array());
    sort_fields_->expose_in_ui_attrs_group(kAttrsGroup);
}

void VersionSort::publishSortFields() {
    if (!sort_fields_) {
        return;
    }
    nlohmann::json groups = nlohmann::json::array();
    for (const pms::SortField &field : pms::kVersionSortFields) {
        if (groups.empty() || groups.back().at("entity") != field.entity) {
            groups.push_back(
                {{"entity", field.entity},
                 {"label", entityLabel(field.entity)},
                 {"fields", nlohmann::json::array()}});
        }
        groups.back()["fields"].push_back(field.key); ///< Menu order follows the allowlist.
    }
    sort_fields_->set_value(utility::JsonStore(groups));
}

void VersionSort::publishSort() {
    if (!version_sort_) {
        return;
    }
    publishing_ = true; ///< set_value notifies the panel before this call returns.
    version_sort_->set_value(utility::JsonStore(sortJson(dal::versionSort())));
    publishing_ = false;
}

void VersionSort::applySort() {
    if (!version_sort_) {
        return;
    }
    const nlohmann::json payload = version_sort_->value();
    if (!payload.is_object()) {
        publishSort(); ///< Drop a write the menu cannot display.
        return;
    }
    const std::string entity = payload.value("entity", std::string());
    const std::string key = payload.value("key", std::string());
    const std::string direction = payload.value("direction", std::string());
    if (!pms::isVersionSortField(entity, key) || (direction != "asc" && direction != "desc")) {
        publishSort(); ///< Keep the previous order on screen.
        return;
    }
    const pms::Sort next{entity, key, direction == "desc"};
    const pms::Sort &current = dal::versionSort();
    if (next.entity == current.entity && next.key == current.key &&
        next.descending == current.descending) {
        return; ///< The same choice does not reload the list.
    }
    dal::setVersionSort(next);
    log::info(
        "ui sort catalog=version entity=" + entity + " key=" + key + " direction=" + direction);
    emit onVersionSortSelected();
}

void VersionSort::attribute_changed(const utility::Uuid &attr_uuid, int role) {
    if (publishing_ || role != module::Attribute::Value) {
        return; ///< A publish must not apply itself.
    }
    if (version_sort_ && attr_uuid == version_sort_->uuid()) {
        applySort();
    }
}

} // namespace xstudio::mikros_shotbrowser
