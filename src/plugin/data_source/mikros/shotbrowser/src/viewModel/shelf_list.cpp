// SPDX-License-Identifier: Apache-2.0
/**
 * @file viewModel/shelf_list.cpp
 * @brief Shelf list attributes and DAL selection.
 */

#include "viewModel/shelf_list.hpp"

#include "model/dal/dal.hpp"
#include "model/log.hpp"

#include "pms/expr_json.hpp"

#include <QUrl>

#include <exception>
#include <map>
#include <memory>
#include <vector>

namespace xstudio::mikros_shotbrowser {
namespace {

const char *kAttrsGroup = "mikros_shotbrowser_attributes";

/**
 * @brief Builds one list row for the QML shelf tree.
 * @param shelf Shelf to publish.
 * @param section `user`.
 * @return JSON object.
 */
nlohmann::json shelfRowJson(const poco::Shelf &shelf, const char *section) {
    return nlohmann::json{
        {"id", shelf.id},
        {"name", shelf.name},
        {"filters", shelf.filters.is_null() ? nlohmann::json::object() : shelf.filters},
        {"section", section},
        {"editable", std::string(section) == "user"},
    };
}

/**
 * @brief Parses a filters object into a DAL map.
 * @param filters JSON object of entity → ExprNode.
 * @return Map for setActiveShelf. Empty when filters is empty/null.
 * @throw std::exception When a tree fails exprFromJson.
 */
/**
 * @brief Turns a file-dialog URL into a filesystem path.
 * @param raw `file://` URL or a path that is already local.
 * @return Local path. Empty when `raw` is empty.
 */
std::string localPath(const std::string &raw) {
    if (raw.empty()) {
        return {};
    }
    const QUrl url(QString::fromStdString(raw));
    if (url.isLocalFile()) {
        return url.toLocalFile().toStdString(); ///< file:// from the dialog.
    }
    return raw; ///< Already a local path.
}

std::map<std::string, std::shared_ptr<const pms::ExprNode>> filtersFromJson(
    const nlohmann::json &filters) {
    std::map<std::string, std::shared_ptr<const pms::ExprNode>> out;
    if (!filters.is_object()) {
        return out;
    }
    for (auto it = filters.begin(); it != filters.end(); ++it) {
        if (it.key() == "project" || it.value().is_null()) {
            continue; ///< Project is the panel scope; skip null trees.
        }
        out[it.key()] = pms::exprFromJson(it.value());
    }
    return out;
}

/**
 * @brief Reads shelf ids from the SelectedShelf attribute.
 * @param value JSON array of strings.
 * @return Ids in click order. Empty when the value is not an array.
 */
std::vector<std::string> idsFromJson(const nlohmann::json &value) {
    std::vector<std::string> ids;
    if (!value.is_array()) {
        return ids;
    }
    for (const nlohmann::json &entry : value) {
        if (!entry.is_string()) {
            continue;
        }
        const std::string id = entry.get<std::string>();
        if (!id.empty()) {
            ids.push_back(id);
        }
    }
    return ids;
}

/**
 * @brief Requires both trees.
 * @param left Tree already stored for this entity.
 * @param right Tree from the shelf just added.
 * @return Group node `and`.
 */
std::shared_ptr<const pms::ExprNode> andNodes(
    const std::shared_ptr<const pms::ExprNode> &left,
    const std::shared_ptr<const pms::ExprNode> &right) {
    auto group = std::make_shared<pms::ExprNode>();
    group->op = pms::ExprOp::And;
    group->kind = pms::ExprKind::Group;
    group->args = {left, right}; ///< Both shelves must match this entity.
    return group;
}

/**
 * @brief Folds every selected shelf into one map.
 * @param shelves One filter map per checked shelf, in click order.
 * @return Entity name to ExprNode. Same entity becomes an `and`.
 */
std::map<std::string, std::shared_ptr<const pms::ExprNode>> mergeShelfFilters(
    const std::vector<std::map<std::string, std::shared_ptr<const pms::ExprNode>>> &shelves) {
    std::map<std::string, std::shared_ptr<const pms::ExprNode>> merged;
    for (const auto &filters : shelves) {
        for (const auto &entry : filters) {
            const auto found = merged.find(entry.first);
            if (found == merged.end()) {
                merged.emplace(entry.first, entry.second);
            } else {
                found->second = andNodes(found->second, entry.second);
            }
        }
    }
    return merged;
}

} // namespace

ShelfList::ShelfList(plugin::StandardPlugin &panel) : QObject(nullptr), panel_(panel) {
    store_.load(panel); ///< Preferences before attributes so the first publish is complete.
    initQmlAttributes(panel);
    publishShelves();
    publishShelfFields(); ///< Startup leaves the selection empty, so the tree scope is the whole result.
}

void ShelfList::initQmlAttributes(plugin::StandardPlugin &panel) {
    shelves_ = panel.add_json_attribute("Shelves", "Shelves", nlohmann::json::array());
    shelves_->expose_in_ui_attrs_group(kAttrsGroup);
    selected_shelf_ = panel.add_json_attribute(
        "SelectedShelf", "SelectedShelf", nlohmann::json::array());
    selected_shelf_->expose_in_ui_attrs_group(kAttrsGroup);
    shelf_fields_ =
        panel.add_json_attribute("ShelfFields", "ShelfFields", nlohmann::json::array());
    shelf_fields_->expose_in_ui_attrs_group(kAttrsGroup);
    upsert_shelf_ =
        panel.add_json_attribute("UpsertShelf", "UpsertShelf", nlohmann::json::object());
    upsert_shelf_->expose_in_ui_attrs_group(kAttrsGroup);
    remove_shelf_ = panel.add_string_attribute("RemoveShelf", "RemoveShelf", "");
    remove_shelf_->expose_in_ui_attrs_group(kAttrsGroup);
    move_shelf_ = panel.add_json_attribute("MoveShelf", "MoveShelf", nlohmann::json::object());
    move_shelf_->expose_in_ui_attrs_group(kAttrsGroup);
    export_shelf_ =
        panel.add_json_attribute("ExportShelf", "ExportShelf", nlohmann::json::object());
    export_shelf_->expose_in_ui_attrs_group(kAttrsGroup);
    import_shelf_ = panel.add_string_attribute("ImportShelf", "ImportShelf", "");
    import_shelf_->expose_in_ui_attrs_group(kAttrsGroup);
}

void ShelfList::publishShelves() {
    if (!shelves_) {
        return;
    }
    nlohmann::json tree = nlohmann::json::array();
    for (const poco::Shelf &shelf : store_.shelves()) {
        tree.push_back(shelfRowJson(shelf, "user"));
    }
    shelves_->set_value(utility::JsonStore(tree));
}

void ShelfList::clearSelection() {
    store_.setActiveIds({});
    dal::clearActiveShelf();
    publishSelectedIds(false); ///< UI only; the caller emits onShelfSelected.
}

void ShelfList::publishSelectedIds(bool notify) {
    if (!selected_shelf_) {
        return;
    }
    nlohmann::json ids = nlohmann::json::array();
    for (const std::string &id : store_.activeIds()) {
        ids.push_back(id);
    }
    selected_shelf_->set_value(utility::JsonStore(std::move(ids)), notify);
}

void ShelfList::publishShelfFields() {
    if (!shelf_fields_) {
        return;
    }
    nlohmann::json fields = nlohmann::json::array();
    for (const dal::FilterableField &field : dal::filterableFieldsForShelves()) {
        fields.push_back(
            {{"entity", field.entity},
             {"key", field.key},
             {"type", field.type},
             {"ops", field.ops}});
    }
    shelf_fields_->set_value(utility::JsonStore(fields));
}

void ShelfList::selectShelves(const std::vector<std::string> &shelfIds) {
    std::vector<std::map<std::string, std::shared_ptr<const pms::ExprNode>>> filters;
    std::vector<std::string> kept;
    for (const std::string &shelfId : shelfIds) {
        const std::optional<poco::Shelf> shelf = store_.findById(shelfId);
        if (!shelf) {
            continue; ///< A deleted id must not stay in the active set.
        }
        try {
            filters.push_back(filtersFromJson(shelf->filters));
        } catch (const std::exception &) {
            return; ///< Bad JSON: leave the previous selection alone.
        }
        kept.push_back(shelfId);
    }
    store_.setActiveIds(kept);
    if (kept.empty()) {
        log::info("ui select catalog=shelf none"); ///< No shelf: the tree scope is enough.
        dal::clearActiveShelf();
        emit onShelfSelected();
        return;
    }
    dal::setActiveShelf(mergeShelfFilters(filters)); ///< One map, and per entity.
    std::string names;
    for (const std::string &shelfId : kept) {
        const std::optional<poco::Shelf> shelf = store_.findById(shelfId);
        if (!shelf) {
            continue;
        }
        if (!names.empty()) {
            names += ",";
        }
        names += shelf->name;
    }
    log::info("ui select catalog=shelf names=" + log::quoted(names));
    emit onShelfSelected();
}

void ShelfList::upsertFromJson(const nlohmann::json &payload) {
    if (!payload.is_object()) {
        return;
    }
    poco::Shelf shelf;
    shelf.id = payload.value("id", std::string("new"));
    shelf.name = payload.value("name", std::string());
    if (payload.contains("filters") && payload.at("filters").is_object()) {
        shelf.filters = payload.at("filters");
    } else {
        shelf.filters = nlohmann::json::object();
    }
    if (shelf.name.empty()) {
        return;
    }
    if (shelf.filters.contains("project")) {
        return; ///< Project stays the panel selection, never a shelf term.
    }
    try {
        (void)filtersFromJson(shelf.filters); ///< Reject illegal trees before save.
    } catch (const std::exception &) {
        return;
    }
    const std::string savedId = store_.upsert(std::move(shelf));
    store_.save(panel_);
    publishShelves();
    if (!savedId.empty() && store_.hasActive(savedId)) {
        if (const std::optional<poco::Shelf> saved = store_.findById(savedId)) {
            log::info(
                "ui save catalog=shelf id=" + saved->id + " name=" +
                log::quoted(saved->name)); ///< The displayed shelf changed, so results reload.
        }
        selectShelves(store_.activeIds()); ///< The edited shelf stays with the others.
    }
}

void ShelfList::removeShelf(const std::string &shelfId) {
    const bool displayed = store_.hasActive(shelfId);
    store_.remove(shelfId); ///< Drops the id from the checked set.
    store_.save(panel_);
    if (displayed) {
        publishSelectedIds(false); ///< The attribute matches the set without a second apply.
        selectShelves(store_.activeIds());
    }
    publishShelves();
}

void ShelfList::moveShelf(const std::string &shelfId, std::size_t toIndex) {
    if (!store_.moveTo(shelfId, toIndex)) {
        return;
    }
    store_.save(panel_);
    publishShelves();
}

void ShelfList::exportShelf(const std::string &shelfId, const std::string &path) {
    const std::string file = localPath(path); ///< Dialog URLs become a filesystem path.
    if (shelfId.empty() || file.empty() || !store_.exportShelf(shelfId, file)) {
        return; ///< Missing shelf or unwritable path: the list stays as it is.
    }
    log::info("ui export catalog=shelf id=" + shelfId + " path=" + log::quoted(file));
}

void ShelfList::importShelf(const std::string &path) {
    const std::string file = localPath(path); ///< Dialog URLs become a filesystem path.
    std::optional<poco::Shelf> shelf = store_.importShelf(file);
    if (!shelf) {
        return; ///< Unreadable file: the user list stays as it is.
    }
    try {
        (void)filtersFromJson(shelf->filters); ///< Same rejection as a save from the editor.
    } catch (const std::exception &) {
        return; ///< Illegal filter tree: do not add the shelf.
    }
    const std::string savedId = store_.upsert(std::move(*shelf)); ///< New id, so a shared file never replaces a shelf.
    store_.save(panel_); ///< Keep the new shelf with the other user shelves.
    publishShelves(); ///< The user section shows the imported shelf.
    log::info("ui import catalog=shelf id=" + savedId + " path=" + log::quoted(file));
}

void ShelfList::moveFromJson(const nlohmann::json &payload) {
    if (!payload.is_object()) {
        return;
    }
    const std::string id = payload.value("id", std::string());
    if (id.empty() || !payload.contains("toIndex") || !payload.at("toIndex").is_number_integer()) {
        return;
    }
    const auto toIndex = payload.at("toIndex").get<std::size_t>();
    moveShelf(id, toIndex);
}

void ShelfList::attribute_changed(const utility::Uuid &attr_uuid, int role) {
    if (role != module::Attribute::Value) {
        return;
    }
    if (selected_shelf_ && attr_uuid == selected_shelf_->uuid()) {
        selectShelves(idsFromJson(selected_shelf_->value()));
        return;
    }
    if (upsert_shelf_ && attr_uuid == upsert_shelf_->uuid()) {
        upsertFromJson(upsert_shelf_->value());
        upsert_shelf_->set_value(utility::JsonStore(nlohmann::json::object()));
        return;
    }
    if (remove_shelf_ && attr_uuid == remove_shelf_->uuid()) {
        const std::string id = remove_shelf_->value();
        remove_shelf_->set_value("");
        if (!id.empty()) {
            removeShelf(id);
        }
        return;
    }
    if (move_shelf_ && attr_uuid == move_shelf_->uuid()) {
        moveFromJson(move_shelf_->value());
        move_shelf_->set_value(utility::JsonStore(nlohmann::json::object()));
        return;
    }
    if (export_shelf_ && attr_uuid == export_shelf_->uuid()) {
        const nlohmann::json payload = export_shelf_->value();
        export_shelf_->set_value(utility::JsonStore(nlohmann::json::object())); ///< Clear so the same path can export again.
        if (!payload.is_object()) {
            return;
        }
        const std::string id = payload.value("id", std::string());
        const std::string path = payload.value("path", std::string());
        if (!id.empty() && !path.empty()) {
            exportShelf(id, path);
        }
        return;
    }
    if (import_shelf_ && attr_uuid == import_shelf_->uuid()) {
        const std::string path = import_shelf_->value();
        import_shelf_->set_value(""); ///< Clear so the same file can import again.
        if (!path.empty()) {
            importShelf(path);
        }
    }
}

} // namespace xstudio::mikros_shotbrowser
