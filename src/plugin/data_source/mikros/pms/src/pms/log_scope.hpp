// SPDX-License-Identifier: Apache-2.0
/**
 * @file pms/log_scope.hpp
 * @brief Thread-local request id and catalog name for one in-flight query.
 */
#pragma once

#include <cstdint>
#include <exception>
#include <string>

namespace pms {

/**
 * @brief Request id and catalog name visible to the query running on this thread.
 */
struct LogScopeState {
    std::uint64_t request = 0; ///< Id the panel checks before applying a page.
    std::string catalog;       ///< Catalog name, such as `version` or `media`.
};

/**
 * @brief Installs a request id and catalog for the current thread.
 *
 * The destructor restores the scope that was active before, including none.
 * Query traces read it so a cache line and a ShotGrid line name the click.
 */
class LogScope {
  public:
    /**
     * @brief Remembers the previous scope and installs this one.
     * @param request Request id of the catalog load.
     * @param catalog Catalog name mailed with the page.
     */
    LogScope(std::uint64_t request, std::string catalog);

    /**
     * @brief Restores the scope that was active when this one was created.
     */
    ~LogScope();

    LogScope(const LogScope &) = delete;
    LogScope &operator=(const LogScope &) = delete;

  private:
    LogScopeState previous_; ///< Scope to restore, empty when none was active.
    bool previous_active_ = false; ///< True when `previous_` was a real scope.
};

/**
 * @brief True when a `LogScope` is active on this thread.
 * @return False before any scope, and after the outermost scope ends.
 */
bool logScopeActive();

/**
 * @brief Returns the scope installed on this thread.
 * @return The active scope. Empty request and catalog when none is active.
 */
const LogScopeState &currentLogScope();

/**
 * @brief Formats the active scope as log fields.
 * @return `request=<id> catalog=<name> ` when a scope is active, otherwise empty.
 */
std::string logScopeFields();

/**
 * @brief Formats one failed find as a single log line.
 *
 * A ShotGrid message becomes `shotgrid error` with its HTTP status. Any other
 * exception becomes `error source=dal`. The active scope is included when set.
 *
 * @param caught Exception caught around a find or an update.
 * @return The line, without the `[mikros]` prefix.
 */
std::string formatFailure(const std::exception &caught);

/**
 * @brief Formats one non-ShotGrid error as a single log line.
 * @param source Place that failed, such as `create_playlist`.
 * @param step Step inside that place. Empty omits the field.
 * @param detail Short reason. Quotes and backslashes are escaped.
 * @return `error` plus the active scope, `source`, optional `step`, and `detail`.
 */
std::string formatError(const char *source, const char *step, const std::string &detail);

} // namespace pms
