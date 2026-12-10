// SPDX-License-Identifier: Apache-2.0
/**
 * @file model/shelf_store.hpp
 * @brief In-memory user shelves, preferences, and one-shelf JSON files.
 */
#pragma once

#include "model/poco/shelf.hpp"

#include "xstudio/plugin_manager/plugin_base.hpp"

#include <optional>
#include <string>
#include <vector>

namespace xstudio::mikros_shotbrowser {

/**
 * @brief User shelves persisted under the shotbrowser preference path.
 *
 */
class ShelfStore {
  public:
    /**
     * @brief Preference path for the shelves JSON array.
     * @return Absolute preference path.
     */
    static const char *preferencePath();

    /**
     * @brief Loads user shelves from the panel preferences.
     * @param panel Panel whose actor system owns the global store.
     */
    void load(plugin::StandardPlugin &panel);

    /**
     * @brief Writes user shelves to the panel preferences.
     * @param panel Panel whose actor system owns the global store.
     */
    void save(plugin::StandardPlugin &panel) const;

    /**
     * @brief User shelves currently in memory.
     * @return Shelves in display order.
     */
    const std::vector<poco::Shelf> &shelves() const { return shelves_; }

    /**
     * @brief Inserts or replaces one shelf by id.
     * @param shelf Shelf to keep. Id `"new"` becomes a fresh uuid. Id `"all"` is the old virtual shelf and is ignored.
     * @return The stored shelf id, or empty when ignored.
     */
    std::string upsert(poco::Shelf shelf);

    /**
     * @brief Removes one user shelf by id.
     * @param id Shelf id. `"all"` is the old virtual shelf and is ignored.
     */
    void remove(const std::string &id);

    /**
     * @brief Moves one user shelf to a new index for display order.
     * @param id Shelf id. `"all"` is the old virtual shelf and is ignored.
     * @param toIndex Destination in `[0, size)`. Clamped. No-op when unchanged or missing.
     * @return True when the vector order changed.
     */
    bool moveTo(const std::string &id, std::size_t toIndex);

    /**
     * @brief Finds a user shelf by id.
     * @param id Shelf id.
     * @return The shelf, or empty when missing.
     */
    std::optional<poco::Shelf> findById(const std::string &id) const;

    /**
     * @brief Writes one user shelf to a JSON file.
     * @param id User shelf id. An unknown id and the old virtual id `"all"` are ignored.
     * @param path Destination path.
     * @return False when the shelf is missing or the file cannot be opened.
     */
    bool exportShelf(const std::string &id, const std::string &path) const;

    /**
     * @brief Reads one shelf file.
     * @param path Source path.
     * @return Shelf with id `"new"`, or empty when the file is unreadable or the object is invalid.
     */
    std::optional<poco::Shelf> importShelf(const std::string &path) const;

    /**
     * @brief Ids of the shelves currently checked, in click order.
     * @return Selected ids. Empty when none.
     */
    const std::vector<std::string> &activeIds() const { return active_ids_; }

    /**
     * @brief True when this shelf is checked.
     * @param id Shelf id.
     * @return True when `id` is in the active set.
     */
    bool hasActive(const std::string &id) const;

    /**
     * @brief Replaces the checked set.
     * @param ids Shelf ids in click order, or empty to clear.
     */
    void setActiveIds(std::vector<std::string> ids);

  private:
    std::vector<poco::Shelf> shelves_; ///< User shelves only.
    std::vector<std::string> active_ids_; ///< Checked shelf ids, in click order.
};

} // namespace xstudio::mikros_shotbrowser
