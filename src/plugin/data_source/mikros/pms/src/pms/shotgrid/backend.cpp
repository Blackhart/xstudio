// SPDX-License-Identifier: Apache-2.0
/**
 * @file shotgrid/backend.cpp
 * @brief ShotGrid REST find backend.
 */

#include "pms/shotgrid/backend.hpp"

#include "pms/error.hpp"
#include "pms/shotgrid/field_schema.hpp"
#include "pms/shotgrid/translate.hpp"

#include <cpp-httplib/httplib.h>
#include <nlohmann/json.hpp>

#include <memory>
#include <utility>
#include <vector>

namespace {

/**
 * @brief Access token parsed from a successful auth body. Not stored yet.
 */
struct IssuedToken {
    std::string access;                 ///< Bearer token.
    std::optional<std::string> refresh; ///< New refresh token, when the body has one.
    int expiresIn = 0;                  ///< Seconds until `access` expires.
};

/**
 * @brief Reads a token body without touching the stored session.
 * @param response HTTP result from `/auth/access_token`.
 * @return Parsed token.
 * @throw Error When the status is not 2xx or the token is missing.
 */
IssuedToken readIssuedToken(const httplib::Result &response) {
    if (response->status < 200 || response->status >= 300) {
        throw pms::Error(
            "shotgrid: auth HTTP " + std::to_string(response->status) + ": " + response->body);
    }
    const nlohmann::json body = nlohmann::json::parse(response->body);
    if (!body.contains("access_token") || !body.contains("expires_in")) {
        throw pms::Error("shotgrid: auth response missing token");
    }
    IssuedToken issued;
    issued.access = body.at("access_token").get<std::string>();
    issued.expiresIn = body.at("expires_in").get<int>();
    if (body.contains("refresh_token") && body["refresh_token"].is_string()) {
        issued.refresh = body.at("refresh_token").get<std::string>();
    }
    return issued;
}

} // namespace

namespace pms {
namespace {

constexpr const char *kApiRoot = "/api/v1.1";
constexpr const char *kAcceptJson = "application/json";
constexpr const char *kContentTypeHash = "application/vnd+shotgun.api3_hash+json";
constexpr const char *kContentTypeArray = "application/vnd+shotgun.api3_array+json";
constexpr const char *kContentTypeJson = "application/json";
constexpr int kMaxPageSize = 500;

/**
 * @brief REST collection for a mapped ShotGrid type.
 * @param typeName Mapping type, e.g. `Project`.
 * @return Plural name used in `/entity/{collection}`. Anything else is used as written.
 */
std::string findCollectionName(const std::string &typeName) {
    if (typeName == "Project") {
        return "projects";
    } else if (typeName == "Sequence") {
        return "sequences";
    } else if (typeName == "Shot") {
        return "shots";
    } else if (typeName == "Asset") {
        return "assets";
    } else if (typeName == "Playlist") {
        return "playlists";
    } else if (typeName == "Version") {
        return "versions";
    } else if (typeName == "Note") {
        return "notes";
    }
    return typeName;
}

/**
 * @brief Wraps a basic condition so the hash content type always gets a complex filter.
 * @param filters Leaf array or complex filter object.
 * @return Object with `logical_operator` and `conditions`.
 */
nlohmann::json wrapAsHashFilter(nlohmann::json filters) {
    if (!filters.is_array()) {
        return filters;
    }
    nlohmann::json wrapped;
    wrapped["logical_operator"] = "and";
    wrapped["conditions"] = nlohmann::json::array({std::move(filters)});
    return wrapped;
}

std::unique_ptr<httplib::Client> openHttpClient(const std::string &baseUrl) {
    auto client = std::make_unique<httplib::Client>(baseUrl);
    client->set_connection_timeout(30, 0);
    client->set_read_timeout(120, 0);
    return client;
}

[[noreturn]] void throwIfNoHttpResponse(const char *what, const httplib::Result &response) {
    throw Error(
        std::string("shotgrid: ") + what + " (" + httplib::to_string(response.error()) + ")");
}

/**
 * @brief Whole milliseconds since `started`.
 * @param started Clock value taken just before the HTTP call.
 * @return Elapsed time. Zero when the call returns in the same millisecond.
 */
std::int64_t millisecondsSince(std::chrono::steady_clock::time_point started) {
    const auto elapsed = std::chrono::steady_clock::now() - started;
    return std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();
}

} // namespace

ShotGridBackend::ShotGridBackend(ShotGridSite site, const std::string &mapping_path)
    : site_(std::move(site)), mapping_(ShotGridMapping::load(mapping_path)) {}

ShotGridBackend::ShotGridBackend(ShotGridSite site, ShotGridMapping mapping)
    : site_(std::move(site)), mapping_(std::move(mapping)) {}

void ShotGridBackend::setSearchLog(std::function<void(const std::string &)> searchLog) {
    std::lock_guard<std::mutex> lock(mutex_);
    searchLog_ = std::move(searchLog);
}

void ShotGridBackend::setAuthLog(std::function<void(const std::string &)> authLog) {
    std::lock_guard<std::mutex> lock(mutex_);
    authLog_ = std::move(authLog);
}

void ShotGridBackend::setCredentialSink(std::function<void(const std::string &)> sink) {
    std::lock_guard<std::mutex> lock(mutex_);
    credentialSink_ = std::move(sink);
}

const ShotGridSchema &ShotGridBackend::extractSchemaFromIR(const Ir &ir) const {
    mapping_.throwIfNamesMissing();
    throwIfBaseUrlEmpty();
    const ShotGridSchema *schema = mapping_.findSchema(ir.entity);
    if (!schema) {
        throw Error("shotgrid: unknown entity \"" + ir.entity + "\"");
    }
    return *schema;
}

void ShotGridBackend::throwIfBaseUrlEmpty() const {
    if (site_.base_url.empty()) {
        throw Error("shotgrid: base_url is empty");
    }
}

bool ShotGridBackend::hasUsableToken() const {
    const auto now = std::chrono::steady_clock::now();
    return access_token_ && now + std::chrono::seconds(30) < token_expires_;
}

void ShotGridBackend::connectIfNeeded() {
    if (hasUsableToken()) {
        return;
    }
    const bool spentRefresh = refresh_token_.has_value(); ///< A failed refresh cannot be sent again.
    httplib::Result response = requestAccessToken();
    if (response->status < 200 || response->status >= 300) {
        if (spentRefresh) {
            refresh_token_.reset();
        }
    }
    storeAccessToken(response);
}

std::string ShotGridBackend::copyAccessToken() {
    std::lock_guard<std::mutex> lock(mutex_);
    connectIfNeeded(); ///< The copy is taken only after a usable token is stored.
    return *access_token_;
}

std::string ShotGridBackend::refreshAccessToken() {
    std::lock_guard<std::mutex> lock(mutex_);
    forgetTokens(); ///< A 401 does not reuse the token that was refused.
    connectIfNeeded();
    return *access_token_;
}

httplib::Params ShotGridBackend::buildAuthParams() const {
    if (refresh_token_) {
        httplib::Params params;
        params.emplace("grant_type", "refresh_token");
        params.emplace("refresh_token", *refresh_token_);
        return params;
    }
    if (user_mode_) {
        throw Error("shotgrid: user session expired"); ///< A spent user session is not replaced.
    }
    throw Error("shotgrid: not signed in");
}

httplib::Result ShotGridBackend::postAuth(const httplib::Params &params) {
    auto client = openHttpClient(site_.base_url);
    const httplib::Headers headers = {{"Accept", kAcceptJson}};
    const std::string path = std::string(kApiRoot) + "/auth/access_token";
    const auto started = std::chrono::steady_clock::now(); ///< The token grant is its own request.
    httplib::Result response = client->Post(path, headers, params);
    logRequest("POST " + path, millisecondsSince(started), nullptr); ///< The params carry the token.
    if (!response) {
        throwIfNoHttpResponse("auth request failed", response);
    }
    return response;
}

httplib::Result ShotGridBackend::requestAccessToken() { return postAuth(buildAuthParams()); }

void ShotGridBackend::storeAccessToken(const httplib::Result &response) {
    const IssuedToken issued = readIssuedToken(response); ///< Throws before any field changes.
    access_token_ = issued.access;
    if (issued.refresh) {
        refresh_token_ = std::move(*issued.refresh);
    }
    token_expires_ = std::chrono::steady_clock::now() + std::chrono::seconds(issued.expiresIn);
    logAuth(issued.expiresIn);
    notifyCredentialSink();
}

ShotGridIdentity ShotGridBackend::signInWithSessionToken(const std::string &sessionToken) {
    std::lock_guard<std::mutex> lock(mutex_);
    throwIfBaseUrlEmpty();
    if (sessionToken.empty()) {
        throw Error("shotgrid: session token is empty");
    }
    httplib::Params params;
    params.emplace("grant_type", "session_token");
    params.emplace("session_token", sessionToken);
    const IssuedToken issued = readIssuedToken(postAuth(params)); ///< Failure leaves the previous session.
    forgetTokens();
    user_mode_ = true;
    session_id_ = sessionToken;
    access_token_ = issued.access;
    refresh_token_ = issued.refresh;
    token_expires_ = std::chrono::steady_clock::now() + std::chrono::seconds(issued.expiresIn);
    label_ = readSignedInLabel(); ///< A failed lookup still leaves the user signed in.
    logAuth(issued.expiresIn);
    notifyCredentialSink();
    return copyIdentity();
}

ShotGridIdentity ShotGridBackend::signInWithRefreshToken(const std::string &refreshToken) {
    std::lock_guard<std::mutex> lock(mutex_);
    throwIfBaseUrlEmpty();
    if (refreshToken.empty()) {
        throw Error("shotgrid: refresh token is empty");
    }
    httplib::Params params;
    params.emplace("grant_type", "refresh_token");
    params.emplace("refresh_token", refreshToken);
    const IssuedToken issued = readIssuedToken(postAuth(params)); ///< Failure leaves the previous session.
    forgetTokens();
    user_mode_ = true; ///< `session_id_` stays, so a later session grant can still be stored.
    access_token_ = issued.access;
    refresh_token_ = issued.refresh;
    token_expires_ = std::chrono::steady_clock::now() + std::chrono::seconds(issued.expiresIn);
    if (label_.empty()) {
        label_ = readSignedInLabel();
    }
    logAuth(issued.expiresIn);
    notifyCredentialSink();
    return copyIdentity();
}

void ShotGridBackend::signOut() {
    std::lock_guard<std::mutex> lock(mutex_);
    user_mode_ = false;
    session_id_.clear();
    label_.clear();
    forgetTokens(); ///< The next connect has no token until the next sign-in.
}

ShotGridIdentity ShotGridBackend::identity() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return copyIdentity();
}

ShotGridIdentity ShotGridBackend::copyIdentity() const {
    ShotGridIdentity id;
    id.user = user_mode_;
    id.label = label_;
    if (!user_mode_) {
        return id;
    }
    if (refresh_token_) {
        id.refresh_token = *refresh_token_;
    }
    id.session_id = session_id_;
    return id;
}

std::string ShotGridBackend::readSignedInLabel() const {
    if (!access_token_) {
        return {};
    }
    const std::string url = std::string(kApiRoot) +
                            "/entity/human_users/_search?fields=login,name&page%5Bsize%5D=1&page%"
                            "5Bnumber%5D=1";
    nlohmann::json filters = nlohmann::json::array();
    filters.push_back("id");
    filters.push_back("is");
    filters.push_back(0); ///< ShotGrid uses id 0 for the current human user.
    nlohmann::json body;
    body["filters"] = std::move(filters);
    auto client = openHttpClient(site_.base_url);
    const httplib::Headers headers = {
        {"Authorization", "Bearer " + *access_token_},
        {"Accept", kAcceptJson},
    };
    const auto started = std::chrono::steady_clock::now();
    httplib::Result response = client->Post(url.c_str(), headers, body.dump(), kContentTypeArray);
    logRequest(url, millisecondsSince(started), &body); ///< The filter names the current user, not a token.
    if (!response || response->status < 200 || response->status >= 300) {
        return {}; ///< The token is already stored. The label is optional.
    }
    try {
        const nlohmann::json payload = nlohmann::json::parse(response->body);
        if (!payload.contains("data") || !payload["data"].is_array() || payload["data"].empty()) {
            return {};
        }
        const nlohmann::json &row = payload["data"].front();
        const nlohmann::json &attributes =
            row.contains("attributes") && row["attributes"].is_object() ? row["attributes"] : row;
        if (attributes.contains("login") && attributes["login"].is_string()) {
            const std::string login = attributes["login"].get<std::string>();
            if (!login.empty()) {
                return login;
            }
        }
        if (attributes.contains("name") && attributes["name"].is_string()) {
            return attributes["name"].get<std::string>();
        }
    } catch (const std::exception &) {
        return {};
    }
    return {};
}

void ShotGridBackend::logAuth(int expiresIn) const {
    if (!authLog_) {
        return;
    }
    authLog_("auth ok user=" + label_ + " expires_in=" + std::to_string(expiresIn));
}

void ShotGridBackend::notifyCredentialSink() const {
    if (!user_mode_ || !refresh_token_ || !credentialSink_) {
        return;
    }
    credentialSink_(*refresh_token_); ///< The sink stores it. It must not re-enter this backend.
}

void ShotGridBackend::forgetTokens() {
    access_token_.reset();
    refresh_token_.reset();
}

nlohmann::json ShotGridBackend::fetchFieldSchema(
    const std::string &ownerType, const std::string &field) {
    const std::string url = std::string(kApiRoot) + "/schema/" + shotGridSchemaEntityName(ownerType) +
                            "/fields/" + field;
    auto send = [this, &url](const std::string &token) {
        auto client = openHttpClient(site_.base_url);
        const httplib::Headers headers = {
            {"Authorization", "Bearer " + token},
            {"Accept", kAcceptJson},
        };
        const auto started = std::chrono::steady_clock::now();
        httplib::Result response = client->Get(url, headers);
        logRequest("GET " + url, millisecondsSince(started), nullptr); ///< The path names the schema leaf.
        return response;
    };
    std::string token = copyAccessToken(); ///< The GET runs without `mutex_`.
    httplib::Result response = send(token);
    if (!response) {
        throwIfNoHttpResponse("schema request failed", response);
    }
    if (response->status == 401) {
        token = refreshAccessToken();
        response = send(token);
        if (!response) {
            throwIfNoHttpResponse("schema request failed after re-auth", response);
        }
    }
    if (response->status < 200 || response->status >= 300) {
        throw Error(
            "shotgrid: schema HTTP " + std::to_string(response->status) + ": " + response->body);
    }
    return nlohmann::json::parse(response->body);
}

ShotGridFieldInfo ShotGridBackend::fieldSchema(const std::string &ownerType, const std::string &field) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (const ShotGridFieldInfo *cached = fieldSchemas_.find(ownerType, field)) {
            return *cached; ///< Copy before a later insert can rehash the map.
        }
    }
    const nlohmann::json body = fetchFieldSchema(ownerType, field); ///< GET, copied token, without this lock.
    ShotGridFieldInfo info = shotGridFieldInfoFromJson(body);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        fieldSchemas_.store(ownerType, field, info);
    }
    return info;
}

nlohmann::json ShotGridBackend::buildRequestBody(const Ir &ir) {
    nlohmann::json body = nlohmann::json::object();
    const FieldSchemaResolve resolve = [this](const std::string &owner, const std::string &field) {
        return fieldSchema(owner, field); ///< name_* on multi_entity becomes cached_display_name.
    };
    const nlohmann::json filters = shotgridFiltersFromIr(ir, mapping_, resolve);
    if (filters.is_null()) {
        body["filters"] = nlohmann::json::array(); ///< No criterion: an empty array lists every row.
        return body;
    }
    body["filters"] = wrapAsHashFilter(filters);
    return body;
}

std::string ShotGridBackend::buildEntityUrl(const ShotGridSchema &schema) const {
    return std::string(kApiRoot) + "/entity/" + findCollectionName(schema.shotgridName) + "/_search";
}

std::string ShotGridBackend::buildSummarizeUrl(const ShotGridSchema &schema) const {
    return std::string(kApiRoot) + "/entity/" + findCollectionName(schema.shotgridName) +
           "/_summarize";
}

nlohmann::json ShotGridBackend::buildSummarizeBody(const Ir &ir) {
    nlohmann::json body = buildRequestBody(ir);
    body["summary_fields"] = nlohmann::json::array(
        {nlohmann::json{{"field", "id"}, {"type", "count"}}});
    return body;
}

std::size_t ShotGridBackend::readSummarizeCount(const httplib::Result &response) const {
    const nlohmann::json payload = nlohmann::json::parse(response->body);
    const nlohmann::json *summaries = nullptr;
    if (payload.contains("data") && payload["data"].is_object() &&
        payload["data"].contains("summaries")) {
        summaries = &payload["data"]["summaries"];
    } else if (payload.contains("summaries")) {
        summaries = &payload["summaries"];
    }
    if (!summaries || !summaries->is_object() || !summaries->contains("id")) {
        throw Error("shotgrid: summarize response missing summaries.id");
    }
    const nlohmann::json &id = (*summaries)["id"];
    if (id.is_number_integer()) {
        return static_cast<std::size_t>(id.get<std::int64_t>());
    }
    if (id.is_number_unsigned()) {
        return id.get<std::size_t>();
    }
    throw Error("shotgrid: summarize summaries.id is not an int");
}

std::string ShotGridBackend::appendFields(
    std::string url, const ShotGridSchema &schema, const Ir &ir) const {
    const std::vector<std::string> *domainFields =
        ir.fields ? &(*ir.fields) : nullptr;
    const std::vector<std::string> fields = shotgridFieldNames(schema, domainFields);
    url += "?fields=";
    for (std::size_t i = 0; i < fields.size(); ++i) {
        if (i != 0) {
            url += ',';
        }
        url += fields[i];
    }
    return url;
}

std::string ShotGridBackend::appendSort(
    std::string url, const ShotGridSchema &schema, const Ir &ir) const {
    if (ir.sort) {
        return url + "&sort=" + shotgridSortParameter(*ir.sort); ///< Version menu order.
    }
    const ShotGridSchemaField *idField = schema.findField("id");
    return url + "&sort=" + (idField ? idField->shotgrid : "id");
}

std::string ShotGridBackend::appendPage(std::string url, const Ir &ir) const {
    const int pageSize = ir.limit && *ir.limit < static_cast<std::size_t>(kMaxPageSize)
                             ? static_cast<int>(*ir.limit)
                             : kMaxPageSize;
    const std::size_t number = pageNumber(ir.cursor); ///< Empty cursor is page 1.
    return url + "&page%5Bsize%5D=" + std::to_string(pageSize) + "&page%5Bnumber%5D=" +
           std::to_string(number);
}

void ShotGridBackend::logRequest(
    const std::string &url, std::int64_t milliseconds, const nlohmann::json *body) const {
    if (!searchLog_) {
        return;
    }
    std::string line = url + " ms=" + std::to_string(milliseconds); ///< Duration sits before the JSON.
    if (body) {
        line += " " + body->dump();
    }
    searchLog_(std::move(line));
}

httplib::Result ShotGridBackend::sendSearch(
    const std::string &url, const nlohmann::json &body, const std::string &accessToken) {
    const bool hashFilter = body.at("filters").is_object();
    const char *contentType = hashFilter ? kContentTypeHash : kContentTypeArray;
    auto client = openHttpClient(site_.base_url);
    const httplib::Headers headers = {
        {"Authorization", "Bearer " + accessToken},
        {"Accept", kAcceptJson},
    };
    const auto started = std::chrono::steady_clock::now();
    httplib::Result response = client->Post(url.c_str(), headers, body.dump(), contentType);
    logRequest(url, millisecondsSince(started), &body); ///< One line per attempt, including a 401 retry.
    return response;
}

httplib::Result ShotGridBackend::postSearch(const std::string &url, const nlohmann::json &body) {
    std::string token = copyAccessToken(); ///< The Post runs without `mutex_`.
    httplib::Result response = sendSearch(url, body, token);
    if (!response) {
        throwIfNoHttpResponse("search request failed", response);
    }
    if (response->status != 401) {
        return response;
    }
    token = refreshAccessToken();
    response = sendSearch(url, body, token);
    if (!response) {
        throwIfNoHttpResponse("search request failed after re-auth", response);
    }
    return response;
}

void ShotGridBackend::throwIfSearchFailed(const httplib::Result &response) const {
    if (response->status < 200 || response->status >= 300) {
        throw Error(
            "shotgrid: search HTTP " + std::to_string(response->status) + ": " + response->body);
    }
}

Page ShotGridBackend::readRecords(
    const httplib::Result &response, const ShotGridSchema &schema, const Ir &ir) const {
    const nlohmann::json payload = nlohmann::json::parse(response->body);
    if (!payload.contains("data") || !payload["data"].is_array()) {
        throw Error("shotgrid: search response missing data");
    }
    Page page;
    for (const nlohmann::json &row : payload["data"]) {
        page.rows.push_back(shotgridRecordFromJson(row, schema));
    }
    if (ir.limit && page.rows.size() == *ir.limit) {
        page.next_cursor = std::to_string(pageNumber(ir.cursor) + 1); ///< Full page: ask for the next number.
    }
    return page;
}

Page ShotGridBackend::buildPage(
    const httplib::Result &response, const ShotGridSchema &schema, const Ir &ir) const {
    throwIfSearchFailed(response);
    return readRecords(response, schema, ir);
}

Page ShotGridBackend::find(const Ir &ir) {
    const ShotGridSchema &schema = extractSchemaFromIR(ir);
    std::string url = buildEntityUrl(schema);
    url = appendFields(url, schema, ir);
    url = appendSort(url, schema, ir);
    url = appendPage(url, ir);
    const nlohmann::json body = buildRequestBody(ir);
    const httplib::Result response = postSearch(url, body);
    return buildPage(response, schema, ir);
}

std::string ShotGridBackend::buildUpdateUrl(
    const ShotGridSchema &schema, std::int64_t id) const {
    return std::string(kApiRoot) + "/entity/" + findCollectionName(schema.shotgridName) + "/" +
           std::to_string(id);
}

httplib::Result ShotGridBackend::sendUpdate(
    const std::string &url, const nlohmann::json &body, const std::string &accessToken) {
    auto client = openHttpClient(site_.base_url);
    const httplib::Headers headers = {
        {"Authorization", "Bearer " + accessToken},
        {"Accept", kAcceptJson},
    };
    const auto started = std::chrono::steady_clock::now();
    httplib::Result response = client->Put(url.c_str(), headers, body.dump(), kContentTypeJson);
    logRequest(url, millisecondsSince(started), &body); ///< One line per attempt, including a 401 retry.
    return response;
}

httplib::Result ShotGridBackend::putUpdate(
    const std::string &url, const nlohmann::json &body) {
    std::string token = copyAccessToken(); ///< The Put runs without `mutex_`.
    httplib::Result response = sendUpdate(url, body, token);
    if (!response) {
        throwIfNoHttpResponse("update request failed", response);
    }
    if (response->status != 401) {
        return response;
    }
    token = refreshAccessToken();
    response = sendUpdate(url, body, token);
    if (!response) {
        throwIfNoHttpResponse("update request failed after re-auth", response);
    }
    return response;
}

void ShotGridBackend::throwIfUpdateFailed(const httplib::Result &response) const {
    if (response->status < 200 || response->status >= 300) {
        throw Error(
            "shotgrid: update HTTP " + std::to_string(response->status) + ": " + response->body);
    }
}

void ShotGridBackend::update(const Ir &ir) {
    const ShotGridSchema &schema = extractSchemaFromIR(ir);
    const std::string url = buildUpdateUrl(schema, ir.id);
    const nlohmann::json body = shotgridUpdateBody(ir, mapping_);
    const httplib::Result response = putUpdate(url, body);
    throwIfUpdateFailed(response); ///< A 2xx confirms the code that was sent.
}

std::size_t ShotGridBackend::count(const Ir &ir) {
    const ShotGridSchema &schema = extractSchemaFromIR(ir);
    const std::string url = buildSummarizeUrl(schema);
    const nlohmann::json body = buildSummarizeBody(ir);
    const httplib::Result response = postSearch(url, body);
    throwIfSearchFailed(response);
    return readSummarizeCount(response);
}

} // namespace pms
