// SPDX-License-Identifier: Apache-2.0
/**
 * @file pms/log_scope.cpp
 * @brief Thread-local request scope and the failure line that reads it.
 */

#include "pms/log_scope.hpp"

#include <algorithm>
#include <cctype>
#include <string_view>

namespace pms {
namespace {

/**
 * @brief Scope installed on this thread. Inactive until the first `LogScope`.
 */
struct ThreadScope {
    LogScopeState state; ///< Request and catalog of the innermost scope.
    bool active = false; ///< False when no `LogScope` is on the stack.
};

/**
 * @brief The scope of the thread that is running a query.
 * @return Mutable thread-local scope.
 */
ThreadScope &threadScope() {
    thread_local ThreadScope scope;
    return scope;
}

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

/**
 * @brief True when `body` looks like an HTML document.
 * @param body HTTP response body.
 * @return True for a doctype or html tag, ignoring case and leading space.
 */
bool bodyIsHtml(const std::string &body) {
    std::size_t start = 0;
    while (start < body.size() && std::isspace(static_cast<unsigned char>(body[start]))) {
        ++start;
    }
    const std::string head = body.substr(start, 15);
    std::string lower;
    lower.reserve(head.size());
    for (const char ch : head) {
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return lower.rfind("<!doctype", 0) == 0 || lower.rfind("<html", 0) == 0;
}

constexpr std::size_t kDetailLimit = 200;

/**
 * @brief Collapses whitespace and caps the length of an error body.
 * @param body Raw HTTP or exception detail.
 * @return A single short field, or `html response (N bytes)`.
 */
std::string shortenDetail(const std::string &body) {
    if (bodyIsHtml(body)) {
        return "html response (" + std::to_string(body.size()) + " bytes)";
    }
    std::string flat;
    flat.reserve(std::min(body.size(), kDetailLimit));
    bool space = false;
    for (const char ch : body) {
        if (flat.size() >= kDetailLimit) {
            break;
        }
        if (std::isspace(static_cast<unsigned char>(ch))) {
            if (!space && !flat.empty()) {
                flat.push_back(' ');
                space = true;
            }
            continue;
        }
        space = false;
        flat.push_back(ch);
    }
    return flat;
}

/**
 * @brief HTTP status parsed out of a ShotGrid error message.
 */
struct ParsedHttpStatus {
    bool present = false; ///< True when `code` was read after `"HTTP "`.
    int code = 0;         ///< Status digits, or 0 when `present` is false.
    std::string detail;   ///< Body after `": "`, empty when the separator is absent.
};

/**
 * @brief Reads an HTTP status that follows `"HTTP "` in a shotgrid message.
 * @param text Text after the `shotgrid: ` prefix.
 * @return The status when the digits are present, otherwise `present == false`.
 */
ParsedHttpStatus parseHttpStatus(const std::string &text) {
    ParsedHttpStatus parsed;
    const std::string marker = "HTTP ";
    const std::size_t at = text.find(marker);
    if (at == std::string::npos) {
        return parsed;
    }
    const std::size_t digits = at + marker.size();
    if (digits >= text.size() || !std::isdigit(static_cast<unsigned char>(text[digits]))) {
        return parsed;
    }
    parsed.present = true;
    std::size_t cursor = digits;
    while (cursor < text.size() && std::isdigit(static_cast<unsigned char>(text[cursor]))) {
        parsed.code = parsed.code * 10 + (text[cursor] - '0');
        ++cursor;
    }
    const std::string sep = ": ";
    const std::size_t body = text.find(sep, cursor);
    parsed.detail = body == std::string::npos ? std::string() : text.substr(body + sep.size());
    return parsed;
}

/**
 * @brief True when the exception text was produced by the ShotGrid backend.
 * @param what `exception::what()`.
 * @return True when the text starts with `shotgrid: `.
 */
bool isShotGridMessage(const std::string &what) {
    constexpr std::string_view kPrefix = "shotgrid: ";
    return what.rfind(kPrefix, 0) == 0;
}

} // namespace

LogScope::LogScope(std::uint64_t request, std::string catalog)
    : previous_(threadScope().state), previous_active_(threadScope().active) {
    threadScope().state.request = request;
    threadScope().state.catalog = std::move(catalog);
    threadScope().active = true;
}

LogScope::~LogScope() {
    threadScope().state = previous_;
    threadScope().active = previous_active_;
}

bool logScopeActive() { return threadScope().active; }

const LogScopeState &currentLogScope() { return threadScope().state; }

std::string logScopeFields() {
    if (!logScopeActive()) {
        return {};
    }
    const LogScopeState &scope = currentLogScope();
    return "request=" + std::to_string(scope.request) + " catalog=" + scope.catalog + " ";
}

std::string formatFailure(const std::exception &caught) {
    const std::string scope = logScopeFields();
    const std::string what = caught.what();
    if (isShotGridMessage(what)) {
        constexpr std::string_view kPrefix = "shotgrid: ";
        const std::string rest = what.substr(kPrefix.size());
        const ParsedHttpStatus http = parseHttpStatus(rest);
        const std::string status = http.present ? std::to_string(http.code) : "-";
        const std::string detail = http.present ? http.detail : rest;
        return "shotgrid error " + scope + "status=" + status + " detail=\"" +
               escapeQuoted(shortenDetail(detail)) + "\"";
    }
    return "error " + scope + "source=dal detail=\"" + escapeQuoted(what) + "\"";
}

std::string formatError(const char *source, const char *step, const std::string &detail) {
    std::string line = "error " + logScopeFields() + "source=" + source;
    if (step != nullptr && step[0] != '\0') {
        line += " step=";
        line += step;
    }
    line += " detail=\"" + escapeQuoted(detail) + "\"";
    return line;
}

} // namespace pms
