// SPDX-License-Identifier: Apache-2.0
/**
 * @file pms/shared_session.cpp
 * @brief Builds the process-wide Session and wires optional info traces.
 */

#include "pms/shared_session.hpp"

#include "pms/caching_backend.hpp"
#include "pms/env.hpp"
#include "pms/error.hpp"
#include "pms/ir.hpp"
#include "pms/page.hpp"
#include "pms/pms.hpp"
#include "pms/shotgrid/backend.hpp"
#include "pms/value.hpp"

#if defined(PMS_HAS_FAKE) && PMS_HAS_FAKE
#include "pms/fake/backend.hpp"
#endif

#include <chrono>
#include <cstdint>
#include <iomanip>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <variant>
#include <vector>

namespace pms {
namespace {

/**
 * @brief Process-wide info sink. Empty disables traces.
 * @return Mutable sink reference under the caller's care.
 */
std::function<void(std::string_view)> &infoSink() {
    static std::function<void(std::string_view)> sink;
    return sink;
}

/**
 * @brief Refresh-token sink installed on the ShotGrid backend when it exists.
 * @return Mutable sink. Empty until `setCredentialSink`.
 */
std::function<void(const std::string &)> &credentialSink() {
    static std::function<void(const std::string &)> sink;
    return sink;
}

/**
 * @brief Listeners told when a human session starts or ends.
 */
struct IdentityHub {
    std::mutex mutex; ///< Listeners and the generation counter.
    std::vector<std::function<void(ShotGridIdentityChange)>> listeners; ///< Copied before each call.
    std::uint64_t generation = 0; ///< Increments on each SignedIn or SignedOut.
};

/**
 * @brief Process-wide identity listeners.
 * @return The single hub.
 */
IdentityHub &identityHub() {
    static IdentityHub hub;
    return hub;
}

/**
 * @brief Calls every identity listener outside the hub mutex.
 * @param change SignedIn or SignedOut.
 */
void notifyIdentity(ShotGridIdentityChange change) {
    std::vector<std::function<void(ShotGridIdentityChange)>> listeners;
    {
        std::lock_guard<std::mutex> lock(identityHub().mutex);
        ++identityHub().generation;
        listeners = identityHub().listeners;
    }
    for (const std::function<void(ShotGridIdentityChange)> &listener : listeners) {
        if (listener) {
            listener(change); ///< The listener posts to its actor. It must not re-enter here.
        }
    }
}

/**
 * @brief Forwards one line to the installed sink when present.
 * @param message Trace body.
 */
void emitInfo(std::string_view message) {
    if (infoSink()) {
        infoSink()(message);
    }
}

/**
 * @brief Escapes a name so it can sit inside a quoted log field.
 * @param text Raw domain name.
 * @return Text with quotes and backslashes escaped.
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
 * @brief Drops a trailing newline so the IR block does not end blank.
 * @param text dump() output.
 * @return The same text without a final newline.
 */
std::string trimNewline(std::string text) {
    if (!text.empty() && text.back() == '\n') {
        text.pop_back();
    }
    return text;
}

/**
 * @brief Renders one link for the page log.
 * @param link Entity object stored on a record.
 * @return `{ id, name, type, image }` with empty display fields omitted.
 */
std::string formatLink(const Link &link) {
    std::ostringstream out;
    out << "{ id: " << link.id << ", name: \"" << escapeQuoted(link.name) << "\"";
    if (!link.type.empty()) {
        out << ", type: \"" << escapeQuoted(link.type) << "\"";
    }
    if (!link.image.empty()) {
        out << ", image: \"" << escapeQuoted(link.image) << "\"";
    }
    out << " }";
    return out.str();
}

/**
 * @brief Renders one record field value for the page log.
 * @param value String, int, date, link, link list, filter list, or period.
 * @return Text that fits inside a `{ key: … }` line.
 */
std::string formatFieldValue(const Value &value) {
    if (const auto *text = std::get_if<std::string>(&value)) {
        return "\"" + escapeQuoted(*text) + "\"";
    }
    if (const auto *number = std::get_if<std::int64_t>(&value)) {
        return std::to_string(*number);
    }
    if (const auto *texts = std::get_if<std::vector<std::string>>(&value)) {
        std::ostringstream out;
        out << '[';
        for (std::size_t i = 0; i < texts->size(); ++i) {
            if (i != 0) {
                out << ", ";
            }
            out << '"' << escapeQuoted((*texts)[i]) << '"';
        }
        out << ']';
        return out.str(); ///< Filter list, so a log never reads it as a date.
    }
    if (const auto *numbers = std::get_if<std::vector<std::int64_t>>(&value)) {
        std::ostringstream out;
        out << '[';
        for (std::size_t i = 0; i < numbers->size(); ++i) {
            if (i != 0) {
                out << ", ";
            }
            out << (*numbers)[i];
        }
        out << ']';
        return out.str();
    }
    if (const auto *period = std::get_if<Period>(&value)) {
        return std::to_string(period->count) + " " + period->unit;
    }
    if (const auto *bounds = std::get_if<IntBounds>(&value)) {
        return std::to_string(bounds->low) + " .. " + std::to_string(bounds->high);
    }
    if (const auto *bounds = std::get_if<DateBounds>(&value)) {
        std::ostringstream out;
        out << std::setfill('0') << std::setw(4) << bounds->low.year << '-' << std::setw(2)
            << bounds->low.month << '-' << std::setw(2) << bounds->low.day << " .. "
            << std::setw(4) << bounds->high.year << '-' << std::setw(2) << bounds->high.month
            << '-' << std::setw(2) << bounds->high.day;
        return out.str();
    }
    if (const auto *flag = std::get_if<bool>(&value)) {
        return *flag ? "true" : "false";
    }
    if (const auto *number = std::get_if<double>(&value)) {
        return std::to_string(*number);
    }
    if (const auto *link = std::get_if<Link>(&value)) {
        return formatLink(*link);
    }
    if (const auto *links = std::get_if<std::vector<Link>>(&value)) {
        std::ostringstream out;
        out << "[ ";
        for (std::size_t i = 0; i < links->size(); ++i) {
            if (i != 0) {
                out << ", ";
            }
            out << formatLink((*links)[i]);
        }
        out << " ]";
        return out.str();
    }
    const Date &date = std::get<Date>(value);
    std::ostringstream out;
    out << std::setfill('0') << std::setw(4) << date.year << '-' << std::setw(2) << date.month
        << '-' << std::setw(2) << date.day;
    return out.str();
}

/**
 * @brief Renders the domain page the caller receives.
 * @param source `cache` or `backend`.
 * @param entity Queried entity name.
 * @param page Rows and continuation cursor.
 * @return One `page` body, with every field on each row.
 */
std::string formatPage(const char *source, const std::string &entity, const Page &page) {
    std::ostringstream out;
    out << "page source=" << source << " entity=" << entity << " rows=" << page.rows.size()
        << " next_cursor=";
    if (page.next_cursor) {
        out << '"' << escapeQuoted(*page.next_cursor) << '"';
    } else {
        out << '-';
    }
    for (const Record &row : page.rows) {
        out << "\n  { ";
        bool first = true;
        for (const auto &[key, value] : row.fields) {
            if (!first) {
                out << ", ";
            }
            first = false;
            out << key << ": " << formatFieldValue(value);
        }
        out << " }";
    }
    return out.str();
}

/**
 * @brief True when the process asked for the ShotGrid backend.
 * @return True when `MIKROS_PMS_BACKEND` is `shotgrid`.
 */
bool useShotGrid() { return backend().value == "shotgrid"; }

/**
 * @brief ShotGrid site values read from the environment.
 */
struct ShotGridEnv {
    std::string url;         ///< `SHOTGRID_URL`.
    std::string mappingPath; ///< `SHOTGRID_MAPPING`.
};

/**
 * @brief Reads the ShotGrid site URL and mapping path.
 * @return Site URL and mapping path.
 * @throw Error When one of them is missing or empty.
 */
ShotGridEnv readShotGridEnv() {
    const TextSetting url = shotGridUrl();
    const TextSetting mapping = shotGridMapping();
    if (!url.set || !mapping.set) {
        throw Error("shotgrid: set SHOTGRID_URL, SHOTGRID_MAPPING");
    }
    return ShotGridEnv{url.value, mapping.value};
}

/**
 * @brief Logs the site URL and mapping path.
 * @param env Values from `readShotGridEnv`.
 */
void logShotGridSite(const ShotGridEnv &env) {
    emitInfo(
        "shotgrid site url=\"" + escapeQuoted(env.url) + "\" mapping=\"" +
        escapeQuoted(env.mappingPath) + "\"");
}

/**
 * @brief Cache trace hooks, lifetime, and byte budget.
 * @param backendName `shotgrid` or `fake`.
 * @return Options passed to `CachingBackend`.
 */
CacheOptions buildCacheOptions(const std::string &backendName) {
    CacheOptions options;
    options.ttl = std::chrono::seconds(cacheTtlSeconds().value);
    options.max_bytes = static_cast<std::size_t>(cacheMaxBytes().value);
    options.backend_name = backendName;
    emitInfo(
        "cache ttl_seconds=" + std::to_string(options.ttl.count()) +
        " max_bytes=" + std::to_string(options.max_bytes));
    options.trace_ir = [](const Ir &ir) {
        emitInfo("request intermediate representation\n" + trimNewline(dump(ir)));
    };
    options.trace_cache = [](const char *verdict, const std::string &entity) {
        emitInfo(std::string("cache ") + verdict + " entity=" + entity);
    };
    options.trace_fallback = [](const std::string &name, const std::string &entity) {
        emitInfo("fallback backend=" + name + " entity=" + entity);
    };
    options.trace_page = [](const char *source, const std::string &entity, const Page &page) {
        emitInfo(formatPage(source, entity, page));
    };
    return options;
}

/**
 * @brief Schema path that must be non-empty before load.
 * @return Absolute path from `PMS_SCHEMA_PATH`.
 * @throw Error When `PMS_SCHEMA_PATH` is missing or empty.
 */
std::string requireSchemaPath() {
    const TextSetting path = schemaPath();
    if (path.value.empty()) {
        throw Error("set PMS_SCHEMA_PATH to the domain schema.yaml");
    }
    return path.value;
}

/**
 * @brief Mapping path that must be set for both backends.
 * @return Absolute path from `SHOTGRID_MAPPING`.
 * @throw Error When `SHOTGRID_MAPPING` is missing or empty.
 */
std::string requireMappingPath() {
    const TextSetting path = shotGridMapping();
    if (!path.set || path.value.empty()) {
        throw Error("set SHOTGRID_MAPPING to the ShotGrid mapping YAML");
    }
    return path.value;
}

/**
 * @brief Loads the schema and copies types and operators from the mapping.
 * @return Schema whose fields carry the ShotGrid type.
 */
Schema loadMappedSchema() {
    Schema schema = Schema::load(requireSchemaPath());
    schema.applyMapping(ShotGridMapping::load(requireMappingPath())); ///< Fake uses the same ops.
    return schema;
}

/**
 * @brief Shared backend + CachingBackend + Session for the process.
 *
 * Owns the concrete backend through `unique_ptr` so construction order stays
 * simple with or without FakeBackend.
 */
class SharedPms;

/**
 * @brief The constructed session, or null before the first `sharedSession()`.
 * @return Mutable pointer.
 */
SharedPms *&liveShared() {
    static SharedPms *live = nullptr;
    return live;
}

class SharedPms {
  public:
    /**
     * @brief Returns the process-wide pms session holder.
     * @return The single shared instance.
     */
    static SharedPms &getInstance() {
        static SharedPms shared;
        return shared;
    }

    /**
     * @brief Returns the session used by every find.
     * @return Session bound to the schema and the cache.
     */
    Session &getSession() { return session_; }

    /**
     * @brief Returns the ShotGrid backend when that mode is active.
     * @return Null for the fake backend.
     */
    ShotGridBackend *shotGrid() { return dynamic_cast<ShotGridBackend *>(backend_.get()); }

    /** @brief Drops cached pages so the next find uses the new identity. */
    void clearCache() { cache_.clear(); }

  private:
    SharedPms()
        : backend_(buildBackend()),
          cache_(*backend_, buildCacheOptions(useShotGrid() ? "shotgrid" : "fake")),
          session_(loadMappedSchema(), cache_) {
        liveShared() = this; ///< Later sink updates reach this backend.
    }

    /**
     * @brief Builds the selected concrete backend.
     * @return Owned backend ready for the cache.
     * @throw Error When fake mode is selected without FakeBackend, or ShotGrid
     *     env is incomplete.
     */
    static std::unique_ptr<Backend> buildBackend() {
        if (useShotGrid()) {
            const ShotGridEnv env = readShotGridEnv();
            logShotGridSite(env);
            ShotGridSite site;
            site.base_url = env.url;
            auto sg = std::make_unique<ShotGridBackend>(std::move(site), env.mappingPath);
            sg->setSearchLog(
                [](const std::string &payload) { emitInfo("shotgrid payload " + payload); });
            sg->setAuthLog([](const std::string &line) { emitInfo("shotgrid " + line); });
            sg->setCredentialSink(credentialSink()); ///< A sink set before launch still applies.
            return sg;
        }
#if defined(PMS_HAS_FAKE) && PMS_HAS_FAKE
        return std::unique_ptr<Backend>(new FakeBackend(/*simulate_latency=*/false));
#else
        throw Error("MIKROS_PMS_BACKEND=fake but FakeBackend was not built (copy pms/dev/)");
#endif
    }

    std::unique_ptr<Backend> backend_; ///< Fake or ShotGrid, selected at launch.
    CachingBackend cache_;             ///< Serializes finds and traces them.
    Session session_;                  ///< Schema plus the cache.
};

/**
 * @brief Returns the ShotGrid backend or throws when the process is on fake.
 * @return The live ShotGrid backend.
 * @throw Error When `MIKROS_PMS_BACKEND` is not `shotgrid`.
 */
ShotGridBackend &requireShotGrid() {
    ShotGridBackend *shotGrid = SharedPms::getInstance().shotGrid();
    if (!shotGrid) {
        throw Error("shotgrid: user sign-in is not available");
    }
    return *shotGrid;
}

} // namespace

void setSharedInfoLog(std::function<void(std::string_view)> log) { infoSink() = std::move(log); }

void setCredentialSink(std::function<void(const std::string &)> sink) {
    credentialSink() = std::move(sink);
    if (!liveShared()) {
        return; ///< `buildBackend` copies the sink when the session is created.
    }
    if (ShotGridBackend *shotGrid = liveShared()->shotGrid()) {
        shotGrid->setCredentialSink(credentialSink());
    }
}

void addIdentityListener(std::function<void(ShotGridIdentityChange)> listener) {
    std::lock_guard<std::mutex> lock(identityHub().mutex);
    identityHub().listeners.push_back(std::move(listener));
}

std::uint64_t identityGeneration() {
    std::lock_guard<std::mutex> lock(identityHub().mutex);
    return identityHub().generation;
}

ShotGridIdentity signInWithSessionToken(const std::string &sessionToken) {
    SharedPms &shared = SharedPms::getInstance();
    ShotGridIdentity id = requireShotGrid().signInWithSessionToken(sessionToken);
    shared.clearCache(); ///< A previous user's pages must not be served as this one.
    notifyIdentity(ShotGridIdentityChange::SignedIn);
    return id;
}

ShotGridIdentity signInWithRefreshToken(const std::string &refreshToken) {
    SharedPms &shared = SharedPms::getInstance();
    ShotGridBackend &shotGrid = requireShotGrid();
    const bool wasUser = shotGrid.identity().user;
    ShotGridIdentity id = shotGrid.signInWithRefreshToken(refreshToken);
    if (!wasUser) {
        shared.clearCache(); ///< The first user page must not reuse a previous cache.
        notifyIdentity(ShotGridIdentityChange::SignedIn);
    }
    return id;
}

void signOut() {
    SharedPms &shared = SharedPms::getInstance();
    ShotGridBackend &shotGrid = requireShotGrid();
    const bool wasUser = shotGrid.identity().user;
    shotGrid.signOut();
    if (!wasUser) {
        return; ///< Nobody was signed in.
    }
    shared.clearCache();
    notifyIdentity(ShotGridIdentityChange::SignedOut);
}

ShotGridIdentity identity() {
    if (!liveShared()) {
        return {}; ///< No session yet: nobody is signed in.
    }
    ShotGridBackend *shotGrid = liveShared()->shotGrid();
    if (!shotGrid) {
        return {};
    }
    return shotGrid->identity();
}

Session &sharedSession() { return SharedPms::getInstance().getSession(); }

} // namespace pms
