// SPDX-License-Identifier: Apache-2.0
/**
 * @file request_cache.cpp
 * @brief TTL + LRU table for limited find results and count totals.
 */

#include "pms/request_cache.hpp"

#include "pms/error.hpp"

#include <utility>

namespace pms {

RequestCache::RequestCache(CacheOptions options, Clock clock)
    : options_(std::move(options)), clock_(std::move(clock)) {
    if (options_.max_bytes == 0) {
        throw Error("request cache: max_bytes must be greater than zero");
    }
}

std::chrono::steady_clock::time_point RequestCache::now() const {
    if (clock_) {
        return clock_();
    }
    return std::chrono::steady_clock::now();
}

void RequestCache::noteQuery(const Ir &ir) const { traceQuery(ir); }

void RequestCache::traceQuery(const Ir &ir) const {
    if (options_.trace_ir) {
        options_.trace_ir(ir);
    }
}

void RequestCache::traceLookup(const char *verdict, const Ir &ir) const {
    if (options_.trace_cache) {
        options_.trace_cache(verdict, ir.entity);
    }
}

void RequestCache::traceMiss(const Ir &ir) const {
    if (options_.trace_fallback) {
        options_.trace_fallback(options_.backend_name, ir.entity);
    }
}

void RequestCache::traceResult(const char *source, const Ir &ir, const Page &page) const {
    if (options_.trace_page) {
        options_.trace_page(source, ir.entity, page);
    }
}

std::size_t RequestCache::approxBytes(const Page &page) {
    std::size_t bytes = sizeof(Page);
    for (const Record &row : page.rows) {
        bytes += sizeof(Record);
        for (const auto &[key, value] : row.fields) {
            bytes += key.size();
            if (const auto *text = std::get_if<std::string>(&value)) {
                bytes += text->size();
            } else {
                bytes += 16;
            }
        }
    }
    if (page.next_cursor) {
        bytes += page.next_cursor->size();
    }
    return bytes;
}

std::size_t RequestCache::approxCountBytes() {
    return sizeof(std::size_t);
}

void RequestCache::evictIfNeeded() {
    while (!map_.empty() && total_bytes_ > options_.max_bytes) {
        const std::string &victim = order_.back();
        const auto found = map_.find(victim);
        if (found != map_.end()) {
            total_bytes_ -= found->second.bytes;
            map_.erase(found);
        }
        order_.pop_back();
    }
}

RequestCache::Payload RequestCache::remember(
    const std::string &key,
    Payload payload,
    std::chrono::steady_clock::time_point nowPoint) {
    const auto existing = map_.find(key);
    if (existing != map_.end()) {
        total_bytes_ -= existing->second.bytes; ///< A second store of the same key replaces the first.
        order_.erase(existing->second.order);
        map_.erase(existing);
    }
    Entry entry;
    entry.payload = payload;
    entry.expires = nowPoint + options_.ttl;
    if (const Page *page = std::get_if<Page>(&payload)) {
        entry.bytes = approxBytes(*page);
    } else {
        entry.bytes = approxCountBytes();
    }
    order_.push_front(key);
    entry.order = order_.begin();
    total_bytes_ += entry.bytes;
    map_[key] = std::move(entry);
    evictIfNeeded();
    return payload;
}

std::optional<Page> RequestCache::find(const Ir &ir) {
    std::lock_guard<std::mutex> lock(mutex_);
    traceQuery(ir);
    if (!ir.limit) {
        traceLookup("bypass", ir); ///< A catalog without a page does not fill the table.
        return std::nullopt;
    }
    const std::string key = dump(ir);
    const auto nowPoint = now();
    const auto found = map_.find(key);
    if (found == map_.end()) {
        traceLookup("miss", ir);
        traceMiss(ir);
        return std::nullopt;
    }
    if (found->second.expires <= nowPoint) {
        total_bytes_ -= found->second.bytes;
        order_.erase(found->second.order);
        map_.erase(found);
        traceLookup("miss expired", ir);
        traceMiss(ir);
        return std::nullopt;
    }
    order_.erase(found->second.order); ///< The hit becomes the most recently used key.
    order_.push_front(key);
    found->second.order = order_.begin();
    traceLookup("hit", ir);
    Page *page = std::get_if<Page>(&found->second.payload);
    if (!page) {
        throw Error("request cache: find hit has no page");
    }
    traceResult("cache", ir, *page);
    return *page;
}

void RequestCache::store(const Ir &ir, Page page) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!ir.limit) {
        return;
    }
    traceResult("backend", ir, page);
    remember(dump(ir), std::move(page), now());
}

std::optional<std::size_t> RequestCache::count(const Ir &ir) {
    std::lock_guard<std::mutex> lock(mutex_);
    traceQuery(ir);
    const std::string key = dump(ir);
    const auto nowPoint = now();
    const auto found = map_.find(key);
    if (found == map_.end()) {
        traceLookup("miss", ir);
        traceMiss(ir);
        return std::nullopt;
    }
    if (found->second.expires <= nowPoint) {
        total_bytes_ -= found->second.bytes;
        order_.erase(found->second.order);
        map_.erase(found);
        traceLookup("miss expired", ir);
        traceMiss(ir);
        return std::nullopt;
    }
    order_.erase(found->second.order); ///< The hit becomes the most recently used key.
    order_.push_front(key);
    found->second.order = order_.begin();
    traceLookup("hit", ir);
    const std::size_t *total = std::get_if<std::size_t>(&found->second.payload);
    if (!total) {
        throw Error("request cache: count hit has no total");
    }
    return *total;
}

void RequestCache::store(const Ir &ir, std::size_t total) {
    std::lock_guard<std::mutex> lock(mutex_);
    remember(dump(ir), total, now());
}

void RequestCache::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    map_.clear();
    order_.clear();
    total_bytes_ = 0;
}

std::size_t RequestCache::size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return map_.size();
}

} // namespace pms
