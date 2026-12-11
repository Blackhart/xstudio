// SPDX-License-Identifier: Apache-2.0
/**
 * @file model/log.hpp
 * @brief One prefix for Media Details trace lines. Lines use `[mikros]`.
 */
#pragma once

#include <exception>
#include <string>
#include <string_view>

namespace xstudio::mikros_media_details::log {

/**
 * @brief Writes one info line prefixed with `[mikros]`.
 * @param message Text after the prefix.
 */
void info(std::string_view message);

/**
 * @brief Writes one error line prefixed with `[mikros]`.
 * @param message Text after the prefix.
 */
void error(std::string_view message);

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
 * @param source Place that failed.
 * @param step Step inside that place. Empty omits the field.
 * @param detail Short reason.
 */
void report(const char *source, const char *step, const std::string &detail);

} // namespace xstudio::mikros_media_details::log
