// SPDX-License-Identifier: Apache-2.0
/**
 * @file pms/sort.hpp
 * @brief Version-list sort: the eleven fields a find may order by.
 */
#pragma once

#include <string>

namespace pms {

/**
 * @brief One version-list ordering.
 *
 * `entity` is the domain owner of `key` (`version`, `shot`, `asset`, or
 * `sequence`). `descending` is false for ascending.
 */
struct Sort {
    std::string entity;       ///< Domain entity that owns `key`.
    std::string key;          ///< Domain field name.
    bool descending = false; ///< True for descending order.
};

/**
 * @brief One field the version list may sort on.
 */
struct SortField {
    const char *entity; ///< Domain entity name.
    const char *key;    ///< Domain field name.
};

/**
 * @brief Fields the version sort menu and validate() accept, in menu order.
 */
inline constexpr SortField kVersionSortFields[] = {
    {"version", "id"},
    {"version", "name"},
    {"version", "created_at"},
    {"shot", "id"},
    {"shot", "name"},
    {"shot", "cut_order"},
    {"asset", "id"},
    {"asset", "name"},
    {"sequence", "id"},
    {"sequence", "name"},
    {"sequence", "sequence_order"},
};

/**
 * @brief Default version order: `version.id` ascending.
 * @return The sort used when the menu has not changed the list.
 */
inline Sort defaultVersionSort() { return Sort{"version", "id", false}; }

/**
 * @brief Reports whether a version find may sort on this field.
 * @param entity Domain entity name.
 * @param key Domain field name.
 * @return True when the pair is one of `kVersionSortFields`.
 */
inline bool isVersionSortField(const std::string &entity, const std::string &key) {
    for (const SortField &field : kVersionSortFields) {
        if (entity == field.entity && key == field.key) {
            return true;
        }
    }
    return false;
}

} // namespace pms
