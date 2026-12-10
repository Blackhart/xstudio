// SPDX-License-Identifier: Apache-2.0
/**
 * @file model/shelf_store.cpp
 * @brief Preference-backed shelf list and one-shelf JSON files.
 */

#include "model/shelf_store.hpp"

#include "xstudio/global_store/global_store.hpp"
#include "xstudio/utility/uuid.hpp"

#include <algorithm>
#include <exception>
#include <fstream>

namespace xstudio::mikros_shotbrowser {
namespace {

const char *kShelvesPreference = "/plugin/data_source/mikros_shotbrowser/shelves";
const char *kAllShelfId = "all";

/**
 * @brief Reads one shelf object from preference JSON.
 * @param entry Object with id, name, and filters (or legacy entity/where).
 * @return Shelf, or empty when required fields are missing.
 */
std::optional<poco::Shelf> shelfFromJson(const nlohmann::json &entry) {
    if (!entry.is_object() || !entry.contains("id") || !entry.contains("name")) {
        return std::nullopt;
    }
    poco::Shelf shelf;
    shelf.id = entry.at("id").get<std::string>();
    shelf.name = entry.at("name").get<std::string>();
    if (entry.contains("filters") && entry.at("filters").is_object()) {
        shelf.filters = entry.at("filters");
    } else {
        // Legacy shelves stored a single entity + where tree.
        const std::string legacyEntity = entry.value("entity", std::string());
        nlohmann::json legacyWhere = nullptr;
        if (entry.contains("where") && !entry.at("where").is_null()) {
            legacyWhere = entry.at("where");
        }
        shelf.filters = nlohmann::json::object();
        if (!legacyEntity.empty() && !legacyWhere.is_null()) {
            shelf.filters[legacyEntity] = std::move(legacyWhere);
        }
    }
    if (shelf.id.empty() || shelf.id == kAllShelfId) {
        return std::nullopt; ///< The old virtual All shelf is not a user shelf.
    }
    return shelf;
}

/**
 * @brief Writes one shelf for preference storage.
 * @param shelf Shelf to serialize.
 * @return JSON object.
 */
nlohmann::json shelfToJson(const poco::Shelf &shelf) {
    return nlohmann::json{
        {"id", shelf.id},
        {"name", shelf.name},
        {"filters", shelf.filters.is_null() ? nlohmann::json::object() : shelf.filters},
    };
}

} // namespace

const char *ShelfStore::preferencePath() { return kShelvesPreference; }

void ShelfStore::load(plugin::StandardPlugin &panel) {
    shelves_.clear();
    try {
        global_store::GlobalStoreHelper preferences(panel.system());
        const nlohmann::json stored = preferences.value<nlohmann::json>(kShelvesPreference);
        if (!stored.is_array()) {
            return;
        }
        for (const nlohmann::json &entry : stored) {
            if (std::optional<poco::Shelf> shelf = shelfFromJson(entry)) {
                shelves_.push_back(std::move(*shelf));
            }
        }
    } catch (const std::exception &) {
        shelves_.clear(); ///< Missing preference leaves an empty user list.
    }
}

void ShelfStore::save(plugin::StandardPlugin &panel) const {
    try {
        global_store::GlobalStoreHelper preferences(panel.system());
        nlohmann::json array = nlohmann::json::array();
        for (const poco::Shelf &shelf : shelves_) {
            array.push_back(shelfToJson(shelf));
        }
        preferences.set_value(array, kShelvesPreference);
    } catch (const std::exception &) {
        ///< Read-only or missing preference tree: keep memory as the source of truth.
    }
}

std::string ShelfStore::upsert(poco::Shelf shelf) {
    if (shelf.id.empty() || shelf.id == kAllShelfId) {
        return {};
    }
    if (shelf.id == "new") {
        shelf.id = to_string(utility::Uuid::generate()); ///< Fresh id for a create from QML.
    }
    const std::string id = shelf.id;
    for (poco::Shelf &row : shelves_) {
        if (row.id == id) {
            row = std::move(shelf);
            return id;
        }
    }
    shelves_.push_back(std::move(shelf));
    return id;
}

void ShelfStore::remove(const std::string &id) {
    if (id.empty() || id == kAllShelfId) {
        return;
    }
    shelves_.erase(
        std::remove_if(
            shelves_.begin(),
            shelves_.end(),
            [&id](const poco::Shelf &row) { return row.id == id; }),
        shelves_.end());
    active_ids_.erase(
        std::remove(active_ids_.begin(), active_ids_.end(), id),
        active_ids_.end());
}

bool ShelfStore::moveTo(const std::string &id, std::size_t toIndex) {
    if (id.empty() || id == kAllShelfId || shelves_.empty()) {
        return false;
    }
    const auto from = std::find_if(
        shelves_.begin(),
        shelves_.end(),
        [&id](const poco::Shelf &row) { return row.id == id; });
    if (from == shelves_.end()) {
        return false;
    }
    const std::size_t fromIndex = static_cast<std::size_t>(from - shelves_.begin());
    const std::size_t dest = std::min(toIndex, shelves_.size() - 1);
    if (fromIndex == dest) {
        return false;
    }
    poco::Shelf row = std::move(*from);
    shelves_.erase(from);
    shelves_.insert(shelves_.begin() + static_cast<std::ptrdiff_t>(dest), std::move(row));
    return true;
}

bool ShelfStore::exportShelf(const std::string &id, const std::string &path) const {
    if (id.empty() || id == kAllShelfId || path.empty()) {
        return false; ///< The old virtual All shelf and an empty path are not a user shelf file.
    }
    const std::optional<poco::Shelf> shelf = findById(id);
    if (!shelf) {
        return false; ///< Unknown id: nothing to give away.
    }
    nlohmann::json body = shelfToJson(*shelf);
    body.erase("id"); ///< The recipient always creates a new shelf.
    std::ofstream output(path, std::ios::trunc);
    if (!output) {
        return false; ///< The chosen path cannot be opened.
    }
    output << body.dump(2) << '\n';
    return static_cast<bool>(output);
}

std::optional<poco::Shelf> ShelfStore::importShelf(const std::string &path) const {
    if (path.empty()) {
        return std::nullopt; ///< No file was chosen.
    }
    std::ifstream input(path);
    if (!input) {
        return std::nullopt; ///< Missing or unreadable file.
    }
    nlohmann::json entry;
    try {
        input >> entry;
    } catch (const std::exception &) {
        return std::nullopt; ///< Not JSON.
    }
    if (!entry.is_object() || !entry.contains("name") || !entry.at("name").is_string()) {
        return std::nullopt; ///< A shared shelf needs a name.
    }
    if (!entry.contains("filters") || !entry.at("filters").is_object()) {
        return std::nullopt; ///< Filters are the search the shelf carries.
    }
    if (entry.at("filters").contains("project")) {
        return std::nullopt; ///< Project stays the panel selection, never a shelf term.
    }
    poco::Shelf shelf;
    shelf.id = "new"; ///< upsert assigns a fresh uuid so the file never replaces a shelf.
    shelf.name = entry.at("name").get<std::string>();
    if (shelf.name.empty()) {
        return std::nullopt; ///< A blank label cannot be shown in the user list.
    }
    shelf.filters = entry.at("filters");
    return shelf;
}

std::optional<poco::Shelf> ShelfStore::findById(const std::string &id) const {
    for (const poco::Shelf &row : shelves_) {
        if (row.id == id) {
            return row;
        }
    }
    return std::nullopt;
}

bool ShelfStore::hasActive(const std::string &id) const {
    return std::find(active_ids_.begin(), active_ids_.end(), id) != active_ids_.end();
}

void ShelfStore::setActiveIds(std::vector<std::string> ids) { active_ids_ = std::move(ids); }

} // namespace xstudio::mikros_shotbrowser
