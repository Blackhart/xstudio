// SPDX-License-Identifier: Apache-2.0
/**
 * @file model/log.cpp
 * @brief Formats Shot Browser trace lines for spdlog.
 */

#include "model/log.hpp"

#include "pms/log_scope.hpp"

#include "xstudio/utility/logging.hpp"

#include <string>

namespace xstudio::mikros_shotbrowser::log {
namespace {

/**
 * @brief Escapes quotes and backslashes for a quoted log field.
 * @param text Raw text.
 * @return Text safe to wrap in double quotes.
 */
std::string escapeQuoted(const std::string &text) {
    std::string out;
    out.reserve(text.size());
    for (const char ch : text) {
        if (ch == '\\' || ch == '"') {
            out.push_back('\\');
        }
        out.push_back(ch);
    }
    return out;
}

} // namespace

void info(std::string_view message) { spdlog::info("[mikros] {}", message); }

void error(std::string_view message) { spdlog::error("[mikros] {}", message); }

void select(const char *entity, bool chosen, std::int64_t id, const std::string &name) {
    if (!chosen) {
        info(std::string("ui select catalog=") + entity + " none");
        return;
    }
    info(
        "ui select catalog=" + std::string(entity) + " id=" + std::to_string(id) + " name=" +
        quoted(name));
}

void load(std::uint64_t request, const char *catalog, const char *cause) {
    info(
        "load request=" + std::to_string(request) + " catalog=" + catalog +
        " cause=" + cause);
}

void apply(std::uint64_t request, const char *catalog, std::size_t rows) {
    info(
        "apply request=" + std::to_string(request) + " catalog=" + catalog +
        " rows=" + std::to_string(rows));
}

void drop(const std::string &catalog, std::uint64_t request) {
    info(
        "drop request=" + std::to_string(request) + " catalog=" + catalog + " reason=stale");
}

void failure(const std::exception &caught) { error(pms::formatFailure(caught)); }

void report(const char *source, const char *step, const std::string &detail) {
    error(pms::formatError(source, step, detail));
}

void done(const char *catalog, const char *op, const std::string &fields) {
    std::string line = std::string("done catalog=") + catalog + " op=" + op;
    if (!fields.empty()) {
        line += " ";
        line += fields;
    }
    info(line);
}

std::string quoted(const std::string &text) { return "\"" + escapeQuoted(text) + "\""; }

} // namespace xstudio::mikros_shotbrowser::log
