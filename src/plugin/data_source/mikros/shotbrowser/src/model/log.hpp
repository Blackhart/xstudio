// SPDX-License-Identifier: Apache-2.0
/**
 * @file model/log.hpp
 * @brief One prefix for Shot Browser trace lines.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <exception>
#include <string>
#include <string_view>

namespace xstudio::mikros_shotbrowser::log {

/**
 * @brief Writes one info line prefixed with `[mikros]`.
 * @param message Text after the prefix. May contain newlines.
 */
void info(std::string_view message);

/**
 * @brief Writes one error line prefixed with `[mikros]`.
 * @param message Text after the prefix. May contain newlines.
 */
void error(std::string_view message);

/**
 * @brief Logs the current selection of one catalog.
 *
 * An empty selection is `none`. A chosen row prints `id` and `name`.
 *
 * @param entity Catalog name: `project`, `sequence`, `shot`, or `asset`.
 * @param chosen False when the selector is cleared.
 * @param id Domain id. Ignored when `chosen` is false.
 * @param name Domain name. Ignored when `chosen` is false.
 */
void select(const char *entity, bool chosen, std::int64_t id, const std::string &name);

/**
 * @brief Logs one catalog load that is about to start.
 * @param request Request id shared by the page and, when present, its count.
 * @param catalog Catalog name mailed with the page.
 * @param cause User action that started the load, such as `shot` or `search`.
 */
void load(std::uint64_t request, const char *catalog, const char *cause);

/**
 * @brief Logs one page the panel accepted.
 * @param request Request id of the page.
 * @param catalog Catalog name on the message.
 * @param rows Rows in the page, or the count for a total.
 */
void apply(std::uint64_t request, const char *catalog, std::size_t rows);

/**
 * @brief Logs a worker reply dropped because it no longer matches the UI.
 * @param catalog Catalog name on the message.
 * @param request Request id that was dropped.
 */
void drop(const std::string &catalog, std::uint64_t request);

/**
 * @brief Logs a failed find.
 *
 * ShotGrid messages become `shotgrid error`. Anything else becomes
 * `error source=dal`. The active request scope is included when set.
 *
 * @param caught Exception caught around a DAL find.
 */
void failure(const std::exception &caught);

/**
 * @brief Logs one failure that is not a find.
 * @param source Place that failed, such as `create_playlist`.
 * @param step Step inside that place. Empty omits the field.
 * @param detail Short reason.
 */
void report(const char *source, const char *step, const std::string &detail);

/**
 * @brief Logs the end of an open or a preview.
 * @param catalog `version` or `playlist`.
 * @param op `open` or `preview`.
 * @param fields Remaining `key=value` text. Empty omits the trailing space.
 */
void done(const char *catalog, const char *op, const std::string &fields);

/**
 * @brief Wraps text in quotes for one log field.
 * @param text Raw text. Quotes and backslashes are escaped.
 * @return `"escaped"`.
 */
std::string quoted(const std::string &text);

} // namespace xstudio::mikros_shotbrowser::log
