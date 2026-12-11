// SPDX-License-Identifier: Apache-2.0
/**
 * @file model/log.cpp
 * @brief Formats Media Details trace lines for spdlog.
 */

#include "model/log.hpp"

#include "pms/log_scope.hpp"

#include "xstudio/utility/logging.hpp"

namespace xstudio::mikros_media_details::log {

void info(std::string_view message) { spdlog::info("[mikros] {}", message); }

void error(std::string_view message) { spdlog::error("[mikros] {}", message); }

void failure(const std::exception &caught) { error(pms::formatFailure(caught)); }

void report(const char *source, const char *step, const std::string &detail) {
    error(pms::formatError(source, step, detail));
}

} // namespace xstudio::mikros_media_details::log
