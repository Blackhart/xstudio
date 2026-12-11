// SPDX-License-Identifier: Apache-2.0
/**
 * @file session.cpp
 * @brief Stores the schema, the backend, and the optional request cache.
 */

#include "pms/session.hpp"

#include "pms/backend.hpp"
#include "pms/request_cache.hpp"

#include <utility>

namespace pms {

Session::Session(Schema schema, Backend &backend)
    : schema_(std::move(schema)), backend_(&backend), request_cache_(nullptr) {}

Session::Session(Schema schema, Backend &backend, RequestCache &requestCache)
    : schema_(std::move(schema)), backend_(&backend), request_cache_(&requestCache) {}

} // namespace pms
