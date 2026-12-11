// SPDX-License-Identifier: Apache-2.0
/**
 * @file pms/shotgrid/backend.hpp
 * @brief ShotGrid REST backend for validated find and count queries.
 */
#pragma once

#include "pms/backend.hpp"
#include "pms/shotgrid/field_schema.hpp"
#include "pms/shotgrid/identity.hpp"
#include "pms/shotgrid/mapping.hpp"

#include <cpp-httplib/httplib.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace pms {

/**
 * @brief Site URL for ShotGridBackend.
 *
 * The human session is the only credential. It is stored after sign-in, not here.
 */
struct ShotGridSite {
    std::string base_url; ///< Origin only, e.g. `https://studio.shotgunstudio.com`.
};

/**
 * @brief Executes find() against ShotGrid using a domain↔REST mapping.
 *
 * Calls `POST /api/v1.1/entity/{collection}/_search` as documented at
 * https://developers.shotgridsoftware.com/rest-api/#searching . The collection
 * is the mapped type in plural snake_case. `fields`, `sort`, and `page` are
 * query parameters. The body always contains `filters`: an empty array when the
 * find has no criterion, otherwise a hash filter. Returned attributes are mapped
 * back to domain fields.
 * Pagination uses `page[number]`. The cursor is that number. A debug
 * sink logs the JSON body. A notice sink reports a successful token fetch.
 * Network work is synchronous; call from a worker.
 *
 */
class ShotGridBackend : public Backend {
  public:
    /**
     * @brief Builds a backend bound to a site and a mapping file.
     * @param site Base URL.
     * @param mapping_path Path to the ShotGrid mapping YAML. The DAL passes `SHOTGRID_MAPPING`.
     * @throw Error When the mapping file cannot be loaded.
     */
    ShotGridBackend(ShotGridSite site, const std::string &mapping_path);

    /**
     * @brief Builds a backend with an already loaded mapping (tests).
     * @param site Base URL.
     * @param mapping Domain ↔ ShotGrid map.
     */
    ShotGridBackend(ShotGridSite site, ShotGridMapping mapping);

    /** @brief Returns the mapping loaded at construction. */
    const ShotGridMapping &getMapping() const { return mapping_; }

    /** @brief Returns the site URL passed at construction. */
    const ShotGridSite &getSite() const { return site_; }

    /**
     * @brief Records each finished HTTP call.
     *
     * The text is the path, then `ms=`, then the JSON when the body has no secret.
     * @param searchLog Sink. Empty disables the trace. The text has no credentials.
     */
    void setSearchLog(std::function<void(const std::string &)> searchLog);

    /**
     * @brief Records a short line after a token is issued.
     * @param authLog Sink. Empty disables it. The text has no token or secret.
     */
    void setAuthLog(std::function<void(const std::string &)> authLog);

    /**
     * @brief Receives each new user refresh token.
     *
     * ShotGrid refresh tokens are single-use. The sink must store the new value
     * and must not call back into this backend.
     * @param sink Consumer. Empty disables it. The argument is the refresh token.
     */
    void setCredentialSink(std::function<void(const std::string &)> sink);

    /**
     * @brief Starts the human session from the browser cookie, after the token succeeds.
     * @param sessionToken `_session_id` cookie from `/auth/landing`.
     * @return The human identity, including the new refresh token.
     * @throw Error When the token request fails. The previous session is left as it was.
     */
    ShotGridIdentity signInWithSessionToken(const std::string &sessionToken);

    /**
     * @brief Starts the human session from a stored refresh token, after it succeeds.
     * @param refreshToken Refresh token from a previous user sign-in.
     * @return The human identity. `session_id` stays whatever was already stored.
     * @throw Error When the refresh grant fails. The previous session is left as it was.
     */
    ShotGridIdentity signInWithRefreshToken(const std::string &refreshToken);

    /**
     * @brief Drops the human session. The next request has no token.
     */
    void signOut();

    /**
     * @brief Returns who the next request will authenticate as.
     * @return An empty identity when nobody is signed in, or the human session when `user` is true.
     */
    ShotGridIdentity identity() const;

    /**
     * @brief Runs a validated find against ShotGrid.
     * @param ir Query with optional limit/cursor.
     * @return Page of domain rows.
     * @throw Error When the mapping is incomplete, auth fails, or HTTP fails.
     */
    Page find(const Ir &ir) override;

    /**
     * @brief Runs a validated count against ShotGrid `_summarize`.
     * @param ir Count query with the same filters as find().
     * @return Match count from `summaries.id`.
     * @throw Error When the mapping is incomplete, auth fails, or HTTP fails.
     */
    std::size_t count(const Ir &ir) override;

    /**
     * @brief Writes one field with PUT `/entity/{collection}/{id}`.
     * @param ir Validated update. `value` is a string.
     * @throw Error When the mapping is incomplete, auth fails, or HTTP fails.
     */
    void update(const Ir &ir) override;

  private:
    /**
     * @brief Reads the ShotGrid schema for the entity named in the IR.
     * @param ir Incoming query.
     * @return Schema. The reference stays valid for the backend lifetime.
     * @throw Error When a name is missing, the URL is empty, or the entity is unknown.
     */
    const ShotGridSchema &extractSchemaFromIR(const Ir &ir) const;

    /** @brief Throws when the site URL is empty. */
    void throwIfBaseUrlEmpty() const;

    /** @brief True when the stored token is still valid for at least 30 seconds. */
    bool hasUsableToken() const;

    /** @brief Fetches a token when none is stored or the current one is about to expire. */
    void connectIfNeeded();

    /**
     * @brief Builds the token request body from the refresh token or the site credentials.
     * @return Form fields for `/auth/access_token`.
     * @throw Error When a human session has no refresh token left.
     */
    httplib::Params buildAuthParams() const;

    /**
     * @brief Posts one token request. Does not read or write the stored tokens.
     * @param params Form fields for `/auth/access_token`.
     * @return HTTP result. The caller stores the token.
     * @throw Error When the connection fails before an HTTP status.
     */
    httplib::Result postAuth(const httplib::Params &params);

    /**
     * @brief Posts the token request built from the current session.
     * @return HTTP result. The caller stores the token.
     * @throw Error When the connection fails before an HTTP status.
     */
    httplib::Result requestAccessToken();

    /**
     * @brief Saves the access token from a successful auth response.
     * @param response Result of `requestAccessToken`.
     * @throw Error When the status is not 2xx or the token is missing.
     */
    void storeAccessToken(const httplib::Result &response);

    /** @brief Drops the stored tokens so the next connect asks for a new one. */
    void forgetTokens();

    /**
     * @brief Copies the current identity. The caller holds `mutex_`.
     * @return Script, or the human session.
     */
    ShotGridIdentity copyIdentity() const;

    /**
     * @brief Reads HumanUser `id` 0, which ShotGrid treats as the signed-in user.
     * @return `login`, or `name` when login is empty. Empty when the read fails.
     */
    std::string readSignedInLabel() const;

    /**
     * @brief Logs one issued token without the secret.
     * @param expiresIn Seconds until the access token expires.
     */
    void logAuth(int expiresIn) const;

    /**
     * @brief Passes a new user refresh token to the sink. The caller holds `mutex_`.
     */
    void notifyCredentialSink() const;

    /**
     * @brief Builds the search body. An empty array when the find has no criterion.
     *
     * A `name_*` filter may GET the ShotGrid field schema and cache it.
     *
     * @param ir Incoming query.
     * @return JSON object sent as the POST body.
     */
    nlohmann::json buildRequestBody(const Ir &ir);

    /**
     * @brief Builds `/api/v1.1/entity/{collection}/_search` with no query parameters.
     * @param schema ShotGrid schema for the queried entity.
     * @return The path.
     */
    std::string buildEntityUrl(const ShotGridSchema &schema) const;

    /**
     * @brief Builds `/api/v1.1/entity/{collection}/_summarize` with no query parameters.
     * @param schema ShotGrid schema for the queried entity.
     * @return The path.
     */
    std::string buildSummarizeUrl(const ShotGridSchema &schema) const;

    /**
     * @brief Builds the summarize body: filters plus a count on `id`.
     * @param ir Incoming count query.
     * @return JSON object sent as the POST body.
     */
    nlohmann::json buildSummarizeBody(const Ir &ir);

    /**
     * @brief Returns the ShotGrid schema for one field, fetching it on a cache miss.
     * @param ownerType Entity type that owns the field, such as `PublishedFile`.
     * @param field Leaf field name, such as `sg_sites`.
     * @return `data_type` and `valid_types`.
     * @throw Error When the schema request fails or the body has no `data_type`.
     */
    ShotGridFieldInfo fieldSchema(const std::string &ownerType, const std::string &field);

    /**
     * @brief GET `/api/v1.1/schema/{entity}/fields/{field}`.
     *
     * `{entity}` is the snake_case form of `ownerType`. A 401 drops the token
     * and retries once.
     *
     * @param ownerType Entity type that owns the field.
     * @param field Leaf field name.
     * @return Parsed JSON body.
     * @throw Error When auth fails or the status is not 2xx.
     */
    nlohmann::json fetchFieldSchema(const std::string &ownerType, const std::string &field);

    /**
     * @brief Reads `data.summaries.id` from a summarize response.
     * @param response Successful summarize HTTP result.
     * @return Match count.
     * @throw Error When the summary is missing or not an integer.
     */
    std::size_t readSummarizeCount(const httplib::Result &response) const;

    /**
     * @brief Appends the `fields` query parameter.
     * @param url Path so far.
     * @param schema ShotGrid schema for the queried entity.
     * @param ir Incoming query. Uses `ir.fields` when set.
     * @return URL including `?fields=`.
     */
    std::string appendFields(
        std::string url, const ShotGridSchema &schema, const Ir &ir) const;

    /**
     * @brief Appends the `sort` query parameter.
     *
     * Without `ir.sort`, sort is the mapped id field. With a version sort, the
     * parameter is the ShotGrid path from `shotgridSortParameter`.
     *
     * @param url Path so far.
     * @param schema ShotGrid schema for the queried entity.
     * @param ir Incoming query.
     * @return URL including `&sort=`.
     */
    std::string appendSort(std::string url, const ShotGridSchema &schema, const Ir &ir) const;

    /**
     * @brief Appends `page[size]` and `page[number]`. Size is the limit, capped at 500.
     *
     * Number is 1 when the cursor is empty, otherwise the cursor's page number.
     *
     * @param url Path so far.
     * @param ir Incoming query.
     * @return URL including the page parameters.
     */
    std::string appendPage(std::string url, const Ir &ir) const;

    /**
     * @brief Posts the search. On 401, connects again and posts once more.
     * @param url Full path and query.
     * @param body Request body from `buildRequestBody`.
     * @return HTTP result. Status is checked by `buildPage`.
     * @throw Error When the connection fails before an HTTP status.
     */
    httplib::Result postSearch(const std::string &url, const nlohmann::json &body);

    /**
     * @brief Copies a usable bearer token.
     * @return The access token. The caller sends it without holding `mutex_`.
     * @throw Error When sign-in fails.
     */
    std::string copyAccessToken();

    /**
     * @brief Drops the rejected token and copies the replacement.
     * @return The access token issued after the refresh.
     * @throw Error When sign-in fails.
     */
    std::string refreshAccessToken();

    /**
     * @brief Posts one search. Does not retry.
     * @param url Full path and query.
     * @param body Request body.
     * @param accessToken Bearer token copied under `mutex_`.
     * @return HTTP result, which may have no status.
     */
    httplib::Result sendSearch(
        const std::string &url, const nlohmann::json &body, const std::string &accessToken);

    /**
     * @brief Builds `/api/v1.1/entity/{collection}/{id}`.
     * @param schema ShotGrid schema for the updated entity.
     * @param id Record id.
     * @return The path.
     */
    std::string buildUpdateUrl(const ShotGridSchema &schema, std::int64_t id) const;

    /**
     * @brief Puts one update. Does not retry.
     * @param url Full path.
     * @param body JSON object from `shotgridUpdateBody`.
     * @param accessToken Bearer token copied under `mutex_`.
     * @return HTTP result, which may have no status.
     */
    httplib::Result sendUpdate(
        const std::string &url, const nlohmann::json &body, const std::string &accessToken);

    /**
     * @brief Puts the update. On 401, connects again and puts once more.
     * @param url Full path.
     * @param body JSON object from `shotgridUpdateBody`.
     * @return HTTP result. Status is checked by `throwIfUpdateFailed`.
     * @throw Error When the connection fails before an HTTP status.
     */
    httplib::Result putUpdate(const std::string &url, const nlohmann::json &body);

    /**
     * @brief Throws when the update status is not 2xx.
     * @param response HTTP result from `putUpdate`.
     */
    void throwIfUpdateFailed(const httplib::Result &response) const;

    /**
     * @brief Logs one finished HTTP call when a sink is set.
     * @param url Path, with a method prefix when the call is not a search body.
     * @param milliseconds Time spent in the client call.
     * @param body Request JSON. Null when the body must stay out of the log.
     */
    void logRequest(
        const std::string &url, std::int64_t milliseconds, const nlohmann::json *body) const;

    /**
     * @brief Turns a search response into a domain page.
     * @param response HTTP result from `postSearch`.
     * @param schema ShotGrid schema used to read each row.
     * @param ir Incoming query. A full page sets `next_cursor` to the next page number.
     * @return Domain rows and an optional cursor.
     * @throw Error When the status is not 2xx or `data` is missing.
     */
    Page buildPage(
        const httplib::Result &response, const ShotGridSchema &schema, const Ir &ir) const;

    /**
     * @brief Throws when the search status is not 2xx.
     * @param response HTTP result from `postSearch`.
     */
    void throwIfSearchFailed(const httplib::Result &response) const;

    /**
     * @brief Reads `data` into domain rows and sets the cursor when the page is full.
     * @param response Successful search response.
     * @param schema ShotGrid schema used to read each row.
     * @param ir Incoming query.
     * @return Domain page.
     * @throw Error When `data` is missing.
     */
    Page readRecords(
        const httplib::Result &response, const ShotGridSchema &schema, const Ir &ir) const;

    ShotGridSite site_;
    ShotGridMapping mapping_;
    ShotGridFieldSchemaCache fieldSchemas_; ///< Lazy schema of ShotGrid fields, keyed by type and name.
    std::function<void(const std::string &)> searchLog_;     ///< Search path and body. Empty when off.
    std::function<void(const std::string &)> authLog_;       ///< Auth result line. Empty when off.
    std::function<void(const std::string &)> credentialSink_; ///< New user refresh token. Empty when off.
    mutable std::mutex mutex_; ///< Token fields and the field-schema map. Search HTTP does not take it.
    bool user_mode_ = false;   ///< True while a human session is active.
    std::string session_id_;   ///< Browser `_session_id` while `user_mode_` is true.
    std::string label_;        ///< HumanUser login or name. Empty when nobody is signed in.
    std::optional<std::string> access_token_;
    std::optional<std::string> refresh_token_;
    std::chrono::steady_clock::time_point token_expires_{};
};

} // namespace pms
