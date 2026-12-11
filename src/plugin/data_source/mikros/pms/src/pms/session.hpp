// SPDX-License-Identifier: Apache-2.0
/**
 * @file pms/session.hpp
 * @brief Schema, backend, and optional request cache passed to a verb.
 */
#pragma once

#include "pms/schema.hpp"

namespace pms {

class Backend;
class RequestCache;

/**
 * @brief Schema, execution backend, and the table of previous requests.
 *
 * This is not a user session, a login, or a ShotGrid connection. Build it once
 * when the tool starts and pass it to find(). The query chain does not see it
 * until the verb runs. Several sessions can exist at once.
 *
 * The session does not own the backend or the cache. Both must outlive every
 * find() that uses this session. `requestCache()` is null when no table is bound.
 */
class Session {
  public:
    /**
     * @brief Binds a schema to a backend, with no request cache.
     * @param schema Domain schema, kept by value.
     * @param backend Execution target. Not owned.
     */
    Session(Schema schema, Backend &backend);

    /**
     * @brief Binds a schema to a backend and a request cache.
     * @param schema Domain schema, kept by value.
     * @param backend Execution target. Not owned. ShotGrid, Fake, or a test double.
     * @param requestCache Table of pages and totals. Not owned.
     */
    Session(Schema schema, Backend &backend, RequestCache &requestCache);

    /**
     * @brief Returns the schema used to validate queries.
     * @return The schema stored at construction.
     */
    const Schema &schema() const { return schema_; }

    /**
     * @brief Returns the backend that executes queries.
     * @return The backend passed at construction.
     */
    Backend &backend() const { return *backend_; }

    /**
     * @brief Returns the table of previous requests.
     * @return The cache passed at construction, or null when this session has none.
     */
    RequestCache *requestCache() const { return request_cache_; }

  private:
    Schema schema_;                      ///< Domain schema owned by the session.
    Backend *backend_;                   ///< ShotGrid, Fake, or the test double. Not the table.
    RequestCache *request_cache_ = nullptr; ///< Null until a table is bound.
};

} // namespace pms
