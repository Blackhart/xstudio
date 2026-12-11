// SPDX-License-Identifier: Apache-2.0
/**
 * @file pms/request_cache.hpp
 * @brief Table of limited find pages and count totals, keyed by dump(ir).
 */
#pragma once

#include "pms/ir.hpp"
#include "pms/page.hpp"

#include <chrono>
#include <cstddef>
#include <functional>
#include <list>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <variant>

namespace pms {

/**
 * @brief Bounds and lifetime for RequestCache entries.
 *
 * Limited finds and every count are stored. A find without a limit is not
 * stored, so an unbounded catalog never fills the table.
 */
struct CacheOptions {
    std::chrono::seconds ttl{300};           ///< Lifetime of each cached entry. Five minutes.
    std::size_t max_bytes{64 * 1024 * 1024}; ///< Approximate byte budget for entries.
    /// Name forwarded on a miss (`fake`, `shotgrid`).
    std::string backend_name{"backend"};
    /// Incoming IR, called before the cache lookup. Empty disables the trace.
    std::function<void(const Ir &)> trace_ir;
    /// Cache verdict: `hit`, `miss`, `miss expired`, or `bypass`.
    std::function<void(const char *verdict, const std::string &entity)> trace_cache;
    /// Called on a miss. Receives `backend_name` and the entity.
    std::function<void(const std::string &backend, const std::string &entity)> trace_fallback;
    /// Page returned to the caller. `source` is `cache` or `backend`.
    std::function<void(const char *source, const std::string &entity, const Page &page)>
        trace_page;
};

/**
 * @brief Stores limited find pages and count totals keyed by dump(ir).
 *
 * Thread-safe. find and count only read the table. store only writes it.
 * Entries expire after `ttl`, and the least-recently-used entry is dropped
 * when `max_bytes` is exceeded. Call clear() after a write or a project change.
 */
class RequestCache {
  public:
    /**
     * @brief Clock used to evaluate TTL. Defaults to steady_clock::now.
     */
    using Clock = std::function<std::chrono::steady_clock::time_point()>;

    /**
     * @brief Builds an empty table.
     * @param options TTL and capacity bounds.
     * @param clock Optional clock for tests. Empty uses steady_clock::now.
     * @throw Error When `max_bytes` is zero.
     */
    explicit RequestCache(CacheOptions options = {}, Clock clock = {});

    /**
     * @brief Reads a cached page.
     * @param ir Validated find query.
     * @return The page when the key is still valid. Empty when the key is
     *     missing, expired, or `ir.limit` is unset.
     * @throw Error When a find key holds a count.
     */
    std::optional<Page> find(const Ir &ir);

    /**
     * @brief Stores one find page.
     * @param ir Validated find query. Ignored when `limit` is unset.
     * @param page Page returned by the backend.
     */
    void store(const Ir &ir, Page page);

    /**
     * @brief Reads a cached count.
     * @param ir Validated count query.
     * @return The total when the key is still valid. Empty when the key is
     *     missing or expired.
     * @throw Error When a count key holds a page.
     */
    std::optional<std::size_t> count(const Ir &ir);

    /**
     * @brief Stores one count total.
     * @param ir Validated count query.
     * @param total Match count returned by the backend.
     */
    void store(const Ir &ir, std::size_t total);

    /**
     * @brief Drops every cached entry immediately.
     */
    void clear();

    /**
     * @brief Returns how many entries are currently stored.
     * @return Entry count under the mutex.
     */
    std::size_t size() const;

    /**
     * @brief Forwards one query to the IR trace without reading the table.
     *
     * A find without a limit never calls `find`, so the caller uses this to
     * keep the same IR line.
     *
     * @param ir Query about to run.
     */
    void noteQuery(const Ir &ir) const;

  private:
    using Payload = std::variant<Page, std::size_t>; ///< Find page or count total.

    struct Entry {
        Payload payload;                               ///< Cached response.
        std::chrono::steady_clock::time_point expires; ///< Absolute expiry.
        std::size_t bytes = 0;                         ///< Approximate size.
        std::list<std::string>::iterator order;        ///< LRU node for this key.
    };

    /**
     * @brief Estimates the memory cost of a page for the byte budget.
     * @param page Cached page.
     * @return Rough byte count of rows and cursor.
     */
    static std::size_t approxBytes(const Page &page);

    /**
     * @brief Estimates the memory cost of a count entry.
     * @return Fixed scalar size.
     */
    static std::size_t approxCountBytes();

    /**
     * @brief Evicts least-recently-used entries until within capacity.
     * @note Caller must hold mutex_.
     */
    void evictIfNeeded();

    /**
     * @brief Stores `payload` under `key` and runs LRU eviction.
     * @param key dump(ir).
     * @param payload Page or count to keep.
     * @param nowPoint Time used to compute the expiry.
     * @return The stored payload.
     * @note Caller must hold mutex_.
     */
    Payload remember(
        const std::string &key,
        Payload payload,
        std::chrono::steady_clock::time_point nowPoint);

    /**
     * @brief Returns the current time from clock_ or steady_clock.
     * @return Time point used for TTL checks.
     */
    std::chrono::steady_clock::time_point now() const;

    /** @brief Forwards the incoming IR when `trace_ir` is set. */
    void traceQuery(const Ir &ir) const;
    /** @brief Forwards a cache verdict when `trace_cache` is set. */
    void traceLookup(const char *verdict, const Ir &ir) const;
    /** @brief Forwards a miss when `trace_fallback` is set. */
    void traceMiss(const Ir &ir) const;
    /**
     * @brief Forwards the page handed back to the caller.
     * @param source `cache` or `backend`.
     */
    void traceResult(const char *source, const Ir &ir, const Page &page) const;

    CacheOptions options_;     ///< TTL and capacity.
    Clock clock_;              ///< Optional test clock.
    mutable std::mutex mutex_; ///< Guards map_, order_, and total_bytes_.
    std::unordered_map<std::string, Entry> map_; ///< Key = dump(ir).
    std::list<std::string> order_; ///< LRU order: front = most recently used.
    std::size_t total_bytes_ = 0;  ///< Sum of Entry::bytes.
};

} // namespace pms
