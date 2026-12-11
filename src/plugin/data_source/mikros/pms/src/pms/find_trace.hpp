// SPDX-License-Identifier: Apache-2.0
/**
 * @file pms/find_trace.hpp
 * @brief Thread-local label for one version-list find, so ShotGrid can name it.
 */
#pragma once

#include <cstdint>

namespace pms {

/**
 * @brief Identity of the version-list load that is inside `find` or `count`.
 */
struct FindTrace {
    std::uint64_t request_id = 0; ///< Version-list generation.
    const char *catalog = "";     ///< `version` or `version_count`. A string literal.
};

/**
 * @brief Receives one ShotGrid timing line for the active `FindTrace`.
 *
 * @param event `enter` or `exit`.
 * @param request_id `FindTrace::request_id`.
 * @param catalog `FindTrace::catalog`.
 * @param elapsed_ms Milliseconds since enter. Zero on enter.
 */
using FindTraceLogger =
    void (*)(const char *event, std::uint64_t request_id, const char *catalog, long long elapsed_ms);

/**
 * @brief The trace installed on this thread, or null.
 * @return The active trace.
 */
inline const FindTrace *&findTraceSlot() {
    thread_local const FindTrace *current = nullptr;
    return current;
}

/**
 * @brief Logger installed by the version list. Empty until the first version load.
 * @return Mutable logger pointer.
 */
inline FindTraceLogger &findTraceLoggerSlot() {
    static FindTraceLogger logger = nullptr;
    return logger;
}

/**
 * @brief Trace visible to ShotGrid on this thread.
 * @return Null when this thread is not inside a version-list find.
 */
inline const FindTrace *findTrace() { return findTraceSlot(); }

/**
 * @brief Installs the version-list timing sink. Later calls replace it.
 * @param logger Sink. Null disables the ShotGrid lines.
 */
inline void setFindTraceLogger(FindTraceLogger logger) { findTraceLoggerSlot() = logger; }

/**
 * @brief Forwards one timing line when a logger and a trace are both set.
 * @param event `enter` or `exit`.
 * @param trace Active version-list find.
 * @param elapsed_ms Milliseconds since enter. Zero on enter.
 */
inline void logFindTrace(const char *event, const FindTrace *trace, long long elapsed_ms) {
    if (!trace) {
        return;
    }
    const FindTraceLogger logger = findTraceLoggerSlot();
    if (!logger) {
        return;
    }
    logger(event, trace->request_id, trace->catalog, elapsed_ms);
}

/**
 * @brief Publishes one version-list find on this thread for the scope lifetime.
 */
class FindTraceScope {
  public:
    /**
     * @brief Makes `trace` the current find.
     * @param request_id Version-list generation.
     * @param catalog `version` or `version_count`. Must outlive this scope.
     */
    FindTraceScope(std::uint64_t request_id, const char *catalog) : previous_(findTraceSlot()) {
        current_.request_id = request_id;
        current_.catalog = catalog;
        findTraceSlot() = &current_;
    }

    /** @brief Restores the previous trace. */
    ~FindTraceScope() { findTraceSlot() = previous_; }

    FindTraceScope(const FindTraceScope &) = delete;
    FindTraceScope &operator=(const FindTraceScope &) = delete;

  private:
    FindTrace current_{};              ///< Stored here so the pointer stays valid.
    const FindTrace *previous_ = nullptr; ///< Trace that was current before this scope.
};

} // namespace pms
