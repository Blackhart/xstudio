// SPDX-License-Identifier: Apache-2.0
/**
 * @file utility/media.cpp
 * @brief Resolve version media paths, open/preview playlists, and the retrieve actors.
 */

#include "utility/media.hpp"

#include "model/dal/dal.hpp"
#include "pms/log_scope.hpp"
#include "model/log.hpp"
#include "utility/home.hpp"
#include "utility/sequence_path.hpp"

#include "xstudio/atoms.hpp"
#include "xstudio/caf_error.hpp"
#include "xstudio/media/media_actor.hpp"
#include "xstudio/playlist/playlist.hpp"
#include "xstudio/session/session.hpp"
#include "xstudio/utility/frame_list.hpp"
#include "xstudio/utility/helpers.hpp"
#include "xstudio/utility/json_store.hpp"
#include "xstudio/utility/uuid.hpp"

#include <caf/actor_registry.hpp>
#include <caf/actor_system.hpp>
#include <caf/event_based_actor.hpp>

#include <QEventLoop>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>

#include <algorithm>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <thread>
#include <unordered_set>
#include <utility>

using namespace xstudio;
using namespace xstudio::mikros_shotbrowser;

namespace xstudio::mikros_shotbrowser {

namespace {

constexpr const char *kMikrosVersionMetaPath = "/metadata/mikros/version";

/**
 * @brief Live ephemeral preview playlist (single-click, session-hidden).
 */
struct PreviewState {
    std::int64_t version_id = 0; ///< ShotGrid version currently in preview. 0 = none.
    utility::UuidActor playlist; ///< Hidden preview playlist actor.
    std::uint64_t generation = 0; ///< Bumped on each preview / clear to drop stale work.
};

PreviewState g_preview; ///< One preview playlist per process for this plugin.

/**
 * @brief Writes the ShotGrid version id on the media actor JSON store.
 * @param mediaActor Media that was just spawned.
 * @param versionId ShotGrid version id.
 */
void stampVersionId(caf::actor mediaActor, std::int64_t versionId) {
    anon_mail(
        json_store::set_json_atom_v,
        utility::Uuid(),
        utility::JsonStore(nlohmann::json{{"id", versionId}}),
        std::string(kMikrosVersionMetaPath))
        .send(mediaActor);
}

/**
 * @brief Finds media in `playlist` whose stamped ShotGrid version id matches.
 * @param panel Panel actor that owns the request.
 * @param playlist Playlist whose media are inspected.
 * @param versionId ShotGrid version id to match.
 * @param then_ok Called with the matching media, or nullopt when none.
 * @param then_err Called when listing media fails.
 */
void findPlaylistMediaByVersionId(
    plugin::StandardPlugin &panel,
    caf::actor playlist,
    std::int64_t versionId,
    std::function<void(std::optional<utility::UuidActor>)> then_ok,
    std::function<void(const caf::error &)> then_err) {
    panel.mail(playlist::get_media_atom_v)
        .request(playlist, caf::infinite)
        .then(
            [&panel, versionId, then_ok = std::move(then_ok)](
                const std::vector<utility::UuidActor> &media) {
                if (media.empty()) {
                    if (then_ok) {
                        then_ok(std::nullopt);
                    }
                    return;
                }
                auto remaining = std::make_shared<std::size_t>(media.size());
                auto found = std::make_shared<std::optional<utility::UuidActor>>();
                for (const utility::UuidActor &ua : media) {
                    panel.mail(
                             json_store::get_json_atom_v,
                             utility::Uuid(),
                             std::string(kMikrosVersionMetaPath))
                        .request(ua.actor(), caf::infinite)
                        .then(
                            [remaining, found, ua, versionId, then_ok](
                                const utility::JsonStore &meta) {
                                if (meta.value("id", std::int64_t{0}) == versionId) {
                                    *found = ua;
                                }
                                if (--(*remaining) == 0 && then_ok) {
                                    then_ok(*found);
                                }
                            },
                            [remaining, found, then_ok](const caf::error &) {
                                if (--(*remaining) == 0 && then_ok) {
                                    then_ok(*found);
                                }
                            });
                }
            },
            [then_err = std::move(then_err)](const caf::error &err) {
                if (then_err) {
                    then_err(err);
                }
            });
}

} // namespace

bool regularFile(const std::string &path) {
    if (path.empty()) {
        return false;
    }
    std::error_code error;
    return std::filesystem::is_regular_file(path, error) && !error;
}

SourceChoice chooseSources(bool framesOnDisk, bool movieOnDisk, bool hasUploadedUrl) {
    SourceChoice choice;
    choice.frames = framesOnDisk;
    choice.movieFile = movieOnDisk;
    choice.movieUrl = !movieOnDisk && hasUploadedUrl;
    return choice;
}

std::string sequenceSpec(const std::string &path, const std::string &frameRange) {
    const ResolvedFrames resolved = resolveShotGridFrames(path, frameRange);
    if (!resolved.exists || resolved.xstudio_path.empty()) {
        return {};
    }
    return resolved.xstudio_path;
}

std::filesystem::path movieCachePath(std::int64_t projectId, std::int64_t versionId) {
    const std::filesystem::path root = thumb::movieRoot();
    if (root.empty()) {
        return {};
    }
    return root / std::to_string(projectId) / std::to_string(versionId) / "movie.mp4";
}

bool writeMovie(const std::filesystem::path &path, const std::string &bytes) {
    if (path.empty() || bytes.empty()) {
        return false;
    }
    if (regularFile(path.string())) {
        return true;
    }
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error) {
        return false;
    }
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        return false;
    }
    output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    output.close();
    return regularFile(path.string());
}

std::string fetchMovie(const std::string &url) {
    QEventLoop loop;
    QNetworkAccessManager manager;
    QNetworkRequest request{QUrl(QString::fromStdString(url))};
    request.setTransferTimeout(120000);
    request.setAttribute(
        QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    QNetworkReply *reply = manager.get(request);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();
    std::string body;
    if (reply->error() == QNetworkReply::NoError) {
        const QByteArray bytes = reply->readAll();
        body.assign(bytes.constData(), static_cast<std::size_t>(bytes.size()));
    }
    delete reply;
    return body;
}

bool framesLocallyUsable(const std::string &framesPath, const std::string &frameRange) {
    return !sequenceSpec(framesPath, frameRange).empty();
}

bool needsSignedMovieUrl(
    const std::string &frames,
    const std::string &movie,
    const std::string &frameRange,
    std::int64_t versionId,
    std::int64_t projectId) {
    if (framesLocallyUsable(frames, frameRange)) {
        return false;
    }
    if (regularFile(movie)) {
        return false;
    }
    const std::filesystem::path cache = movieCachePath(projectId, versionId);
    return !regularFile(cache.string());
}

void scheduleVersionTranscodedResolve(
    std::int64_t projectId,
    std::uint64_t requestId,
    const char *catalog,
    const std::vector<poco::VersionListElement> &rows,
    std::function<void(std::vector<poco::VersionTranscodedMedia>)> onBatchReady) {
    if (!onBatchReady || rows.empty() || projectId == -1 || catalog == nullptr) {
        return;
    }
    std::vector<std::int64_t> missing;
    missing.reserve(rows.size());
    std::size_t local = 0;
    for (const poco::VersionListElement &row : rows) {
        if (needsSignedMovieUrl(row.frames, row.movie, row.frame_range, row.id, projectId)) {
            missing.push_back(row.id);
        } else {
            ++local;
        }
    }
    const std::size_t count = rows.size();
    if (missing.empty()) {
        log::info(
            "movies request=" + std::to_string(requestId) + " catalog=" + catalog +
            " count=" + std::to_string(count) + " local=" + std::to_string(local) +
            " resolve=0 ready=0");
        return;
    }
    std::thread([requestId,
                 catalog,
                 count,
                 local,
                 missing = std::move(missing),
                 onBatchReady = std::move(onBatchReady)]() mutable {
        std::vector<poco::VersionTranscodedMedia> found;
        {
            const pms::LogScope scope(requestId, catalog);
            found = dal::findVersionTranscodedMovies(missing);
        }
        std::vector<poco::VersionTranscodedMedia> ready;
        ready.reserve(found.size());
        for (const poco::VersionTranscodedMedia &row : found) {
            if (!row.uploaded_movie.empty()) {
                ready.push_back(row);
            }
        }
        log::info(
            "movies request=" + std::to_string(requestId) + " catalog=" + catalog +
            " count=" + std::to_string(count) + " local=" + std::to_string(local) +
            " resolve=" + std::to_string(missing.size()) + " ready=" +
            std::to_string(ready.size()));
        if (!ready.empty()) {
            onBatchReady(std::move(ready));
        }
    }).detach();
}

ResolvedVersionPaths resolveVersionPaths(
    std::int64_t versionId,
    std::int64_t projectId,
    const std::string &frameRange,
    const std::string &framesPath,
    const std::string &movie,
    const std::string &uploadedMovie) {
    const std::string frames = sequenceSpec(framesPath, frameRange);
    const bool movieOnDisk = regularFile(movie);
    const std::filesystem::path cache = movieCachePath(projectId, versionId);
    const bool cacheOnDisk = regularFile(cache.string());
    const bool hasUrl = !uploadedMovie.empty();
    const SourceChoice choice = chooseSources(!frames.empty(), movieOnDisk, hasUrl);

    ResolvedVersionPaths ready;
    if (choice.frames) {
        ready.frames_spec = frames;
    }
    if (choice.movieFile) {
        ready.movie_path = movie;
    } else if (cacheOnDisk) {
        ready.movie_path = cache.string(); ///< Reuse a previous download without a new signed URL.
    } else if (choice.movieUrl) {
        writeMovie(cache, fetchMovie(uploadedMovie));
        if (regularFile(cache.string())) {
            ready.movie_path = cache.string();
        }
    }
    return ready;
}

/**
 * @brief Makes `playlist` the inspected and viewed media container.
 * @param session Session actor.
 * @param playlist Playlist uuid and actor.
 */
void activatePlaylist(caf::actor session, const utility::UuidActor &playlist) {
    anon_mail(session::active_media_container_atom_v, playlist).send(session);
    anon_mail(session::viewport_active_media_container_atom_v, playlist).send(session);
}

/**
 * @brief Creates `name` or reuses it, activates it, then runs `then_ok`.
 * @param panel Panel actor.
 * @param session Session actor.
 * @param name Non-empty playlist name.
 * @param then_ok Success callback.
 * @param then_err Error callback.
 */
void ensureNamedPlaylist(
    plugin::StandardPlugin &panel,
    caf::actor session,
    const std::string &name,
    std::function<void(utility::UuidActor, std::string)> then_ok,
    std::function<void(const caf::error &)> then_err) {
    panel.mail(session::get_playlist_atom_v, name)
        .request(session, caf::infinite)
        .then(
            [&panel, session, name, then_ok, then_err](caf::actor playlist) {
                if (playlist) {
                    panel.mail(utility::uuid_atom_v)
                        .request(playlist, caf::infinite)
                        .then(
                            [session, name, then_ok, playlist](const utility::Uuid &uuid) {
                                const utility::UuidActor ua(uuid, playlist);
                                activatePlaylist(session, ua);
                                if (then_ok) {
                                    then_ok(ua, name);
                                }
                            },
                            [session, name, then_ok, playlist](const caf::error &) {
                                const utility::UuidActor ua(utility::Uuid(), playlist);
                                activatePlaylist(session, ua);
                                if (then_ok) {
                                    then_ok(ua, name);
                                }
                            });
                    return;
                }
                panel.mail(session::add_playlist_atom_v, name)
                    .request(session, caf::infinite)
                    .then(
                        [session, name, then_ok](
                            const std::pair<utility::Uuid, utility::UuidActor> &created) {
                            activatePlaylist(session, created.second);
                            if (then_ok) {
                                then_ok(created.second, name);
                            }
                        },
                        [then_err](const caf::error &err) {
                            if (then_err) {
                                then_err(err);
                            } else {
                                log::report("create_playlist", "add", caf::to_string(err));
                            }
                        });
            },
            [then_err](const caf::error &err) {
                if (then_err) {
                    then_err(err);
                } else {
                    log::report("create_playlist", "get", caf::to_string(err));
                }
            });
}

void createPlaylist(
    plugin::StandardPlugin &panel,
    const std::string &name,
    std::function<void(utility::UuidActor, std::string)> then_ok,
    std::function<void(const caf::error &)> then_err) {
    auto global = panel.system().registry().template get<caf::actor>(global_registry);
    if (!global) {
        log::report("create_playlist", "session", "session missing");
        if (then_err) {
            then_err(caf::make_error(xstudio_error::error, "session missing"));
        }
        return;
    }
    panel.mail(session::session_atom_v)
        .request(global, caf::infinite)
        .then(
            [&panel, name, then_ok = std::move(then_ok), then_err = std::move(then_err)](
                caf::actor session) {
                if (!name.empty()) {
                    ensureNamedPlaylist(panel, session, name, then_ok, then_err);
                    return;
                }
                panel.mail(utility::name_atom_v, std::string("Playlist {}"), true)
                    .request(session, caf::infinite)
                    .then(
                        [&panel, session, then_ok, then_err](const std::string &nextName) {
                            ensureNamedPlaylist(panel, session, nextName, then_ok, then_err);
                        },
                        [then_err](const caf::error &err) {
                            if (then_err) {
                                then_err(err);
                            } else {
                                log::report("create_playlist", "name", caf::to_string(err));
                            }
                        });
            },
            [then_err = std::move(then_err)](const caf::error &err) {
                if (then_err) {
                    then_err(err);
                } else {
                    log::report("create_playlist", "session", caf::to_string(err));
                }
            });
}

/**
 * @brief Selects a known media uuid as current in `playlist`.
 */
void selectMediaByUuid(
    plugin::StandardPlugin &panel,
    caf::actor playlist,
    const utility::UuidActor &media,
    std::function<void(utility::UuidActor)> then_ok,
    std::function<void(const caf::error &)> then_err) {
    panel.mail(playlist::selection_actor_atom_v)
        .request(playlist, caf::infinite)
        .then(
            [media, then_ok](caf::actor selection) {
                anon_mail(
                    playlist::select_media_atom_v, utility::UuidVector{media.uuid()})
                    .send(selection);
                if (then_ok) {
                    then_ok(media);
                }
            },
            [then_err](const caf::error &err) {
                if (then_err) {
                    then_err(err);
                } else {
                    log::report("select_media", "select", caf::to_string(err));
                }
            });
}

/**
 * @brief Spawns sources and a media actor stamped with the ShotGrid version id.
 *
 * Does not add the media to a playlist. An empty path pair returns a null actor.
 *
 * @param panel Panel actor that owns the spawned actors.
 * @param paths Local frames spec and/or movie path.
 * @param name Media display name.
 * @param versionId ShotGrid version id stored under `/metadata/mikros/version`.
 * @param rate Playlist rate applied to each source.
 * @return The media uuid and actor, or a null actor when no source could be built.
 */
utility::UuidActor spawnVersionMedia(
    plugin::StandardPlugin &panel,
    const ResolvedVersionPaths &paths,
    const std::string &name,
    std::int64_t versionId,
    const utility::FrameRate &rate) {
    utility::UuidActorVector sources;
    utility::Uuid movieSource;
    utility::Uuid framesSource;
    if (!paths.movie_path.empty()) {
        const utility::Uuid uuid = utility::Uuid::generate();
        auto source = panel.spawn<media::MediaSourceActor>(
            "Movie", utility::posix_path_to_uri(paths.movie_path), rate, uuid);
        sources.emplace_back(uuid, source);
        movieSource = uuid;
    }
    if (!paths.frames_spec.empty()) {
        try {
            utility::FrameList frames;
            const bool scan = paths.frames_spec.find('=') == std::string::npos;
            const caf::uri uri =
                utility::parse_cli_posix_path(paths.frames_spec, frames, scan);
            if (!frames.empty()) {
                const utility::Uuid uuid = utility::Uuid::generate();
                auto source = panel.spawn<media::MediaSourceActor>(
                    "Frames", uri, frames, rate, uuid);
                sources.emplace_back(uuid, source);
                framesSource = uuid;
            }
        } catch (const std::exception &caught) {
            log::failure(caught); ///< A bad sequence spec must not drop the movie source.
        }
    }
    if (sources.empty()) {
        return {};
    }
    const utility::Uuid mediaId = utility::Uuid::generate();
    const std::string mediaName = name.empty() ? "Version" : name;
    auto mediaActor = panel.spawn<media::MediaActor>(mediaName, mediaId, sources);
    stampVersionId(mediaActor, versionId); ///< Persist ShotGrid id for later dedupe.
    const utility::Uuid active = movieSource.is_null() ? framesSource : movieSource;
    anon_mail(media::current_media_source_atom_v, active).send(mediaActor);
    return utility::UuidActor(mediaId, mediaActor);
}

/**
 * @brief Spawns sources, stamps the version id, and adds media to the playlist (no select).
 */
void placeVersionMedia(
    plugin::StandardPlugin &panel,
    caf::actor playlist,
    const ResolvedVersionPaths &paths,
    const std::string &name,
    std::int64_t versionId,
    const utility::FrameRate &rate,
    std::function<void(utility::UuidActor)> then_ok,
    std::function<void(const caf::error &)> then_err) {
    const utility::UuidActor media =
        spawnVersionMedia(panel, paths, name, versionId, rate);
    if (!media.actor()) {
        log::report("add_version_to_playlist", "sources", "no sources");
        if (then_err) {
            then_err(caf::make_error(xstudio_error::error, "no media sources"));
        }
        return;
    }
    panel.mail(playlist::add_media_atom_v, media, utility::Uuid())
        .request(playlist, caf::infinite)
        .then(
            [then_ok = std::move(then_ok)](const utility::UuidActor &added) {
                if (then_ok) {
                    then_ok(added);
                }
            },
            [then_err = std::move(then_err)](const caf::error &err) {
                if (then_err) {
                    then_err(err);
                } else {
                    log::report("add_version_to_playlist", "add", caf::to_string(err));
                }
            });
}

void addVersionToPlaylist(
    plugin::StandardPlugin &panel,
    const utility::UuidActor &playlist,
    const ResolvedVersionPaths &paths,
    const std::string &name,
    std::int64_t versionId,
    std::function<void(utility::UuidActor)> then_ok,
    std::function<void(const caf::error &)> then_err) {
    if (paths.frames_spec.empty() && paths.movie_path.empty()) {
        log::report("add_version_to_playlist", "paths", "empty paths");
        if (then_err) {
            then_err(caf::make_error(xstudio_error::error, "empty media paths"));
        }
        return;
    }
    if (!playlist.actor()) {
        log::report("add_version_to_playlist", "playlist", "playlist missing");
        if (then_err) {
            then_err(caf::make_error(xstudio_error::error, "playlist missing"));
        }
        return;
    }
    findPlaylistMediaByVersionId(
        panel,
        playlist.actor(),
        versionId,
        [&panel,
         playlist,
         paths,
         name,
         versionId,
         then_ok = std::move(then_ok),
         then_err = std::move(then_err)](std::optional<utility::UuidActor> existing) {
            if (existing) {
                if (then_ok) {
                    then_ok(*existing); ///< Already in the playlist; do not add again.
                }
                return;
            }
            panel.mail(session::media_rate_atom_v)
                .request(playlist.actor(), caf::infinite)
                .then(
                    [&panel,
                     playlistActor = playlist.actor(),
                     paths,
                     name,
                     versionId,
                     then_ok = std::move(then_ok),
                     then_err = std::move(then_err)](const utility::FrameRate &rate) {
                        placeVersionMedia(
                            panel,
                            playlistActor,
                            paths,
                            name,
                            versionId,
                            rate,
                            then_ok,
                            then_err);
                    },
                    [then_err = std::move(then_err)](const caf::error &err) {
                        if (then_err) {
                            then_err(err);
                        } else {
                            log::report("add_version_to_playlist", "rate", caf::to_string(err));
                        }
                    });
        },
        then_err);
}

void selectAddedMedia(
    plugin::StandardPlugin &panel,
    const utility::UuidActor &playlist,
    std::int64_t versionId,
    std::function<void(utility::UuidActor)> then_ok,
    std::function<void(const caf::error &)> then_err) {
    if (!playlist.actor()) {
        log::report("select_media", "playlist", "playlist missing");
        if (then_err) {
            then_err(caf::make_error(xstudio_error::error, "playlist missing"));
        }
        return;
    }
    findPlaylistMediaByVersionId(
        panel,
        playlist.actor(),
        versionId,
        [&panel, playlist, versionId, then_ok = std::move(then_ok), then_err = std::move(then_err)](
            std::optional<utility::UuidActor> media) {
            if (!media) {
                log::report(
                    "select_media", "missing", "versionId=" + std::to_string(versionId));
                if (then_err) {
                    then_err(caf::make_error(xstudio_error::error, "media missing"));
                }
                return;
            }
            selectMediaByUuid(panel, playlist.actor(), *media, then_ok, then_err);
        },
        then_err);
}

/**
 * @brief Removes every media item from `playlist`, then runs `then_ok`.
 */
void clearPlaylistMedia(
    plugin::StandardPlugin &panel,
    caf::actor playlist,
    std::function<void()> then_ok,
    std::function<void(const caf::error &)> then_err) {
    panel.mail(playlist::get_media_atom_v)
        .request(playlist, caf::infinite)
        .then(
            [&panel, playlist, then_ok = std::move(then_ok), then_err = std::move(then_err)](
                const std::vector<utility::UuidActor> &media) {
                if (media.empty()) {
                    if (then_ok) {
                        then_ok();
                    }
                    return;
                }
                utility::UuidVector ids;
                ids.reserve(media.size());
                for (const utility::UuidActor &ua : media) {
                    ids.push_back(ua.uuid());
                }
                panel.mail(playlist::remove_media_atom_v, ids)
                    .request(playlist, caf::infinite)
                    .then(
                        [then_ok = std::move(then_ok)](bool) {
                            if (then_ok) {
                                then_ok();
                            }
                        },
                        [then_err = std::move(then_err)](const caf::error &err) {
                            if (then_err) {
                                then_err(err);
                            } else {
                                log::report("clear_playlist_media", "clear", caf::to_string(err));
                            }
                        });
            },
            [then_err = std::move(then_err)](const caf::error &err) {
                if (then_err) {
                    then_err(err);
                } else {
                    log::report("clear_playlist_media", "list", caf::to_string(err));
                }
            });
}

/**
 * @brief Resolves session, then runs `then_ok` with it.
 */
void withSession(
    plugin::StandardPlugin &panel,
    std::function<void(caf::actor)> then_ok,
    std::function<void(const caf::error &)> then_err) {
    auto global = panel.system().registry().template get<caf::actor>(global_registry);
    if (!global) {
        log::report("session", "missing", "session missing");
        if (then_err) {
            then_err(caf::make_error(xstudio_error::error, "session missing"));
        }
        return;
    }
    panel.mail(session::session_atom_v)
        .request(global, caf::infinite)
        .then(
            [then_ok = std::move(then_ok), then_err = std::move(then_err)](caf::actor session) {
                if (!session) {
                    if (then_err) {
                        then_err(caf::make_error(xstudio_error::error, "session missing"));
                    }
                    return;
                }
                if (then_ok) {
                    then_ok(session);
                }
            },
            [then_err = std::move(then_err)](const caf::error &err) {
                if (then_err) {
                    then_err(err);
                } else {
                    log::report("session", "get", caf::to_string(err));
                }
            });
}

/**
 * @brief Shows `playlist` in the viewport only (does not change the inspected list).
 */
void activatePreviewViewport(caf::actor session, const utility::UuidActor &playlist) {
    anon_mail(session::viewport_active_media_container_atom_v, playlist).send(session);
}

/**
 * @brief Gets or creates the hidden `preview` playlist, then runs `then_ok`.
 */
void ensurePreviewPlaylist(
    plugin::StandardPlugin &panel,
    std::function<void(utility::UuidActor)> then_ok,
    std::function<void(const caf::error &)> then_err) {
    if (g_preview.playlist) {
        withSession(
            panel,
            [then_ok = std::move(then_ok)](caf::actor session) {
                activatePreviewViewport(session, g_preview.playlist);
                if (then_ok) {
                    then_ok(g_preview.playlist);
                }
            },
            then_err);
        return;
    }
    withSession(
        panel,
        [&panel, then_ok = std::move(then_ok), then_err = std::move(then_err)](
            caf::actor session) {
            // Hidden: not inserted in the session playlist tree.
            panel.mail(session::add_playlist_atom_v, std::string(kPreviewPlaylistName), true)
                .request(session, caf::infinite)
                .then(
                    [session, then_ok](const utility::UuidActor &created) {
                        g_preview.playlist = created;
                        activatePreviewViewport(session, created);
                        if (then_ok) {
                            then_ok(created);
                        }
                    },
                    [then_err](const caf::error &err) {
                        if (then_err) {
                            then_err(err);
                        } else {
                            log::report("preview_playlist", "add", caf::to_string(err));
                        }
                    });
        },
        then_err);
}

void clearPreview(plugin::StandardPlugin &panel) {
    ++g_preview.generation; ///< Drop any in-flight preview_version callbacks.
    g_preview.version_id = 0;
    if (!g_preview.playlist) {
        return;
    }
    const utility::UuidActor preview = g_preview.playlist;
    // Keep the hidden playlist: it is linked to the session, so send_exit would
    // propagate user_shutdown and break open_version / the viewport.
    withSession(
        panel,
        [&panel, preview](caf::actor session) {
            panel.mail(session::viewport_active_media_container_atom_v)
                .request(session, caf::infinite)
                .then(
                    [&panel, session, preview](const utility::UuidActor &viewed) {
                        const bool viewing_preview = viewed.uuid() == preview.uuid();
                        auto clear_media = [&panel, preview]() {
                            clearPlaylistMedia(
                                panel, preview.actor(), [] {}, [](const caf::error &) {});
                        };
                        if (!viewing_preview) {
                            clear_media(); ///< Durable open already moved the viewport.
                            return;
                        }
                        panel.mail(session::active_media_container_atom_v)
                            .request(session, caf::infinite)
                            .then(
                                [session, preview, clear_media](
                                    const utility::UuidActor &inspected) {
                                    if (inspected && inspected.uuid() != preview.uuid()) {
                                        anon_mail(
                                            session::viewport_active_media_container_atom_v,
                                            inspected)
                                            .send(session);
                                    }
                                    clear_media();
                                },
                                [clear_media](const caf::error &) { clear_media(); });
                    },
                    [&panel, preview](const caf::error &) {
                        clearPlaylistMedia(
                            panel, preview.actor(), [] {}, [](const caf::error &) {});
                    });
        },
        [](const caf::error &err) {
            log::report("clear_preview", "session", caf::to_string(err));
        });
}

void onPreviewViewportContainerChanged(
    plugin::StandardPlugin &panel, const utility::UuidActor &viewed) {
    if (!g_preview.playlist) {
        return;
    }
    if (viewed.uuid() == g_preview.playlist.uuid()) {
        return; ///< Still viewing the preview playlist.
    }
    clearPreview(panel);
}

void previewVersion(
    plugin::StandardPlugin &panel,
    const utility::JsonStore &request) {
    const std::int64_t versionId = request.value("versionId", std::int64_t{0});
    const std::string name = request.value("name", std::string());
    if (versionId == 0) {
        return;
    }
    if (versionId == g_preview.version_id && g_preview.playlist) {
        return; ///< Same version already previewed.
    }
    const std::uint64_t gen = ++g_preview.generation;
    retrieveVersionMedia(
        panel,
        request,
        [&panel, versionId, name, gen](ResolvedVersionPaths paths) {
            if (gen != g_preview.generation) {
                return;
            }
            ensurePreviewPlaylist(
                panel,
                [&panel, versionId, name, paths = std::move(paths), gen](
                    utility::UuidActor playlist) {
                    if (gen != g_preview.generation) {
                        return;
                    }
                    clearPlaylistMedia(
                        panel,
                        playlist.actor(),
                        [&panel, playlist, versionId, name, paths, gen]() {
                            if (gen != g_preview.generation) {
                                return;
                            }
                            addVersionToPlaylist(
                                panel,
                                playlist,
                                paths,
                                name,
                                versionId,
                                [&panel, playlist, versionId, name, paths, gen](
                                    utility::UuidActor) {
                                    if (gen != g_preview.generation) {
                                        return;
                                    }
                                    selectAddedMedia(
                                        panel,
                                        playlist,
                                        versionId,
                                        [versionId, name, paths](utility::UuidActor) {
                                            g_preview.version_id = versionId;
                                            log::done(
                                                "version",
                                                "preview",
                                                "id=" + std::to_string(versionId) + " name=" +
                                                    log::quoted(name) + " frames=" +
                                                    log::quoted(paths.frames_spec) + " movie=" +
                                                    log::quoted(paths.movie_path));
                                        },
                                        [versionId](const caf::error &err) {
                                            log::report(
                                                "preview_version",
                                                "select",
                                                "versionId=" + std::to_string(versionId) + " " +
                                                    caf::to_string(err));
                                        });
                                },
                                [versionId](const caf::error &err) {
                                    log::report(
                                        "preview_version",
                                        "add",
                                        "versionId=" + std::to_string(versionId) + " " +
                                            caf::to_string(err));
                                });
                        },
                        [versionId](const caf::error &err) {
                            log::report(
                                "preview_version",
                                "clear",
                                "versionId=" + std::to_string(versionId) + " " +
                                    caf::to_string(err));
                        });
                },
                [versionId](const caf::error &err) {
                    log::report(
                        "preview_version",
                        "playlist",
                        "versionId=" + std::to_string(versionId) + " " + caf::to_string(err));
                });
        },
        [versionId](const caf::error &err) {
            log::report(
                "preview_version",
                "retrieve",
                "versionId=" + std::to_string(versionId) + " " + caf::to_string(err));
        });
}

void openVersion(plugin::StandardPlugin &panel, const utility::JsonStore &request) {
    const std::int64_t versionId = request.value("versionId", std::int64_t{0});
    const std::string name = request.value("name", std::string());
    const std::string playlistName = request.value("playlistName", std::string());
    if (versionId == 0) {
        return;
    }
    clearPreview(panel);
    retrieveVersionMedia(
        panel,
        request,
        [&panel, versionId, name, playlistName](ResolvedVersionPaths paths) {
            createPlaylist(
                panel,
                playlistName,
                [&panel, versionId, name, paths = std::move(paths)](
                    utility::UuidActor playlist, std::string resolvedPlaylistName) {
                    addVersionToPlaylist(
                        panel,
                        playlist,
                        paths,
                        name,
                        versionId,
                        [&panel, playlist, versionId, name, paths, resolvedPlaylistName](
                            utility::UuidActor) {
                            selectAddedMedia(
                                panel,
                                playlist,
                                versionId,
                                [versionId, name, paths, resolvedPlaylistName](
                                    utility::UuidActor) {
                                    log::done(
                                        "version",
                                        "open",
                                        "id=" + std::to_string(versionId) + " name=" +
                                            log::quoted(name) + " frames=" +
                                            log::quoted(paths.frames_spec) + " movie=" +
                                            log::quoted(paths.movie_path) + " playlist=" +
                                            log::quoted(resolvedPlaylistName));
                                },
                                [versionId](const caf::error &err) {
                                    log::report(
                                        "open_version",
                                        "select",
                                        "versionId=" + std::to_string(versionId) + " " +
                                            caf::to_string(err));
                                });
                        },
                        [versionId](const caf::error &err) {
                            log::report(
                                "open_version",
                                "add",
                                "versionId=" + std::to_string(versionId) + " " +
                                    caf::to_string(err));
                        });
                },
                [versionId](const caf::error &err) {
                    log::report(
                        "open_version",
                        "playlist",
                        "versionId=" + std::to_string(versionId) + " " + caf::to_string(err));
                });
        },
        [versionId](const caf::error &err) {
            log::report(
                "open_version",
                "retrieve",
                "versionId=" + std::to_string(versionId) + " " + caf::to_string(err));
        });
}

namespace {

/**
 * @brief One playlist version whose paths are local and ready to spawn.
 */
struct ReadyPlaylistMedia {
    std::int64_t id = 0;     ///< ShotGrid version id.
    std::string name;        ///< Media display name.
    std::string frames_spec; ///< Sequence path xSTUDIO accepts. Empty when none.
    std::string movie_path;  ///< Local movie file or downloaded cache. Empty when none.
};

/**
 * @brief Resolves frames once, then a movie already on disk or in the cache.
 *
 * Does not request a signed URL and does not scan the sequence twice.
 *
 * @param projectId Project id for the movie cache folder.
 * @param row Version row from `findVersionsForPlaylist`.
 * @return Paths filled where a local file exists. Both paths may be empty.
 */
ReadyPlaylistMedia localPaths(std::int64_t projectId, const poco::PlaylistVersionMedia &row) {
    ReadyPlaylistMedia ready;
    ready.id = row.id;
    ready.name = row.name;
    ready.frames_spec = sequenceSpec(row.frames, row.frame_range); ///< One directory listing.
    if (regularFile(row.movie)) {
        ready.movie_path = row.movie;
    } else {
        const std::filesystem::path cache = movieCachePath(projectId, row.id);
        if (regularFile(cache.string())) {
            ready.movie_path = cache.string(); ///< Reuse a previous download.
        }
    }
    return ready;
}

/**
 * @brief Turns playlist version rows into local paths, downloading only the gaps.
 *
 * Versions that still have no frames spec and no movie path are dropped.
 *
 * @param projectId Project id for the movie cache folder.
 * @param rows Ordered rows from `findVersionsForPlaylist`.
 * @return Rows that can be spawned, in the same order.
 */
std::vector<ReadyPlaylistMedia> resolvePlaylistMedia(
    std::int64_t projectId, const std::vector<poco::PlaylistVersionMedia> &rows) {
    std::vector<ReadyPlaylistMedia> ready;
    ready.reserve(rows.size());
    std::vector<std::int64_t> needUrl;
    for (const poco::PlaylistVersionMedia &row : rows) {
        ReadyPlaylistMedia item = localPaths(projectId, row);
        if (item.frames_spec.empty() && item.movie_path.empty()) {
            needUrl.push_back(row.id); ///< Signed URL is the remaining source.
        }
        ready.push_back(std::move(item));
    }
    if (!needUrl.empty()) {
        const std::vector<poco::VersionTranscodedMedia> urls =
            dal::findVersionTranscodedMovies(needUrl); ///< One find for every gap.
        std::map<std::int64_t, std::string> byId;
        for (const poco::VersionTranscodedMedia &url : urls) {
            byId.emplace(url.id, url.uploaded_movie);
        }
        for (ReadyPlaylistMedia &item : ready) {
            if (!item.frames_spec.empty() || !item.movie_path.empty()) {
                continue;
            }
            const auto found = byId.find(item.id);
            if (found == byId.end() || found->second.empty()) {
                continue;
            }
            const std::filesystem::path cache = movieCachePath(projectId, item.id);
            writeMovie(cache, fetchMovie(found->second)); ///< Cache the signed movie.
            if (regularFile(cache.string())) {
                item.movie_path = cache.string();
            }
        }
    }
    ready.erase(
        std::remove_if(
            ready.begin(),
            ready.end(),
            [](const ReadyPlaylistMedia &item) {
                return item.frames_spec.empty() && item.movie_path.empty();
            }),
        ready.end());
    return ready;
}

/**
 * @brief Loads and resolves every version of one playlist on a detached thread.
 *
 * Request and reply use `utility::JsonStore`. The reply `media` array holds
 * `id`, `name`, `framesSpec`, and `moviePath` for versions that have a path.
 */
class RetrievePlaylistMediaActor : public caf::event_based_actor {
  public:
    /**
     * @brief Builds an actor that waits for one playlist-media request.
     * @param cfg CAF actor config.
     */
    explicit RetrievePlaylistMediaActor(caf::actor_config &cfg) : caf::event_based_actor(cfg) {}

    /** @brief Name shown in CAF logs. */
    const char *name() const override { return "RetrievePlaylistMediaActor"; }

    /**
     * @brief Runs the playlist find and the path resolve.
     * @return The one-shot behavior.
     */
    caf::behavior make_behavior() override {
        return {
            [](const utility::JsonStore &request) -> utility::JsonStore {
                nlohmann::json media = nlohmann::json::array();
                try {
                    const std::int64_t playlistId = request.value("playlistId", std::int64_t{0});
                    const std::int64_t projectId = request.value("projectId", std::int64_t{0});
                    const std::vector<poco::PlaylistVersionMedia> rows =
                        dal::findVersionsForPlaylist(playlistId);
                    const std::vector<ReadyPlaylistMedia> ready =
                        resolvePlaylistMedia(projectId, rows);
                    for (const ReadyPlaylistMedia &item : ready) {
                        media.push_back(
                            {{"id", item.id},
                             {"name", item.name},
                             {"framesSpec", item.frames_spec},
                             {"moviePath", item.movie_path}});
                    }
                } catch (const std::exception &caught) {
                    log::failure(caught); ///< A failed retrieve must not take the panel down.
                }
                return utility::JsonStore(nlohmann::json{{"media", std::move(media)}});
            },
        };
    }
};

/**
 * @brief Spawns a detached actor that resolves every version of one playlist.
 * @param panel Panel actor that owns the request.
 * @param playlistId ShotGrid playlist id.
 * @param projectId Project id for the movie cache folder.
 * @param then_ok Called on the panel actor with rows that have a local path.
 * @param then_err Called on the panel actor when the request fails.
 */
void retrievePlaylistMedia(
    plugin::StandardPlugin &panel,
    std::int64_t playlistId,
    std::int64_t projectId,
    std::function<void(std::vector<ReadyPlaylistMedia>)> then_ok,
    std::function<void(const caf::error &)> then_err) {
    const utility::JsonStore request(
        nlohmann::json{{"playlistId", playlistId}, {"projectId", projectId}});
    auto worker = panel.system().spawn<RetrievePlaylistMediaActor, caf::detached>();
    panel.mail(request)
        .request(worker, caf::infinite)
        .then(
            [then_ok = std::move(then_ok)](const utility::JsonStore &payload) {
                if (!then_ok) {
                    return;
                }
                std::vector<ReadyPlaylistMedia> ready;
                const auto &rows = payload.value("media", nlohmann::json::array());
                if (rows.is_array()) {
                    ready.reserve(rows.size());
                    for (const auto &row : rows) {
                        if (!row.is_object()) {
                            continue;
                        }
                        ReadyPlaylistMedia item;
                        item.id = row.value("id", std::int64_t{0});
                        item.name = row.value("name", std::string());
                        item.frames_spec = row.value("framesSpec", std::string());
                        item.movie_path = row.value("moviePath", std::string());
                        ready.push_back(std::move(item));
                    }
                }
                then_ok(std::move(ready));
            },
            [then_err = std::move(then_err)](const caf::error &err) {
                if (then_err) {
                    then_err(err);
                }
            });
}

/**
 * @brief Collects ShotGrid version ids already stamped on media in `playlist`.
 * @param panel Panel actor that owns the request.
 * @param playlist Playlist whose media are inspected.
 * @param then_ok Called with the set of stamped ids. Empty when the playlist has no media.
 * @param then_err Called when listing media fails.
 */
void collectStampedVersionIds(
    plugin::StandardPlugin &panel,
    caf::actor playlist,
    std::function<void(std::unordered_set<std::int64_t>)> then_ok,
    std::function<void(const caf::error &)> then_err) {
    panel.mail(playlist::get_media_atom_v)
        .request(playlist, caf::infinite)
        .then(
            [&panel, then_ok = std::move(then_ok)](const std::vector<utility::UuidActor> &media) {
                auto ids = std::make_shared<std::unordered_set<std::int64_t>>();
                if (media.empty()) {
                    if (then_ok) {
                        then_ok(std::move(*ids));
                    }
                    return;
                }
                auto remaining = std::make_shared<std::size_t>(media.size());
                for (const utility::UuidActor &ua : media) {
                    panel.mail(
                             json_store::get_json_atom_v,
                             utility::Uuid(),
                             std::string(kMikrosVersionMetaPath))
                        .request(ua.actor(), caf::infinite)
                        .then(
                            [remaining, ids, then_ok](const utility::JsonStore &meta) {
                                const std::int64_t versionId = meta.value("id", std::int64_t{0});
                                if (versionId != 0) {
                                    ids->insert(versionId);
                                }
                                if (--(*remaining) == 0 && then_ok) {
                                    then_ok(std::move(*ids));
                                }
                            },
                            [remaining, ids, then_ok](const caf::error &) {
                                if (--(*remaining) == 0 && then_ok) {
                                    then_ok(std::move(*ids));
                                }
                            });
                }
            },
            [then_err = std::move(then_err)](const caf::error &err) {
                if (then_err) {
                    then_err(err);
                }
            });
}

/**
 * @brief Spawns the versions that are not already in `playlist`, then adds them once.
 *
 * One metadata scan skips ids already stamped. The vector `add_media` lets the
 * playhead learn every duration before it rebuilds the timeline.
 *
 * @param panel Panel actor that owns media actors.
 * @param playlist Target playlist.
 * @param ready Resolved rows in playlist order.
 */
void addResolvedPlaylistMedia(
    plugin::StandardPlugin &panel,
    const utility::UuidActor &playlist,
    const std::vector<ReadyPlaylistMedia> &ready) {
    if (!playlist.actor()) {
        log::report("open_playlist", "playlist", "playlist missing");
        return;
    }
    collectStampedVersionIds(
        panel,
        playlist.actor(),
        [&panel, playlist, ready](std::unordered_set<std::int64_t> present) {
            panel.mail(session::media_rate_atom_v)
                .request(playlist.actor(), caf::infinite)
                .then(
                    [&panel, playlist, ready, present = std::move(present)](
                        const utility::FrameRate &rate) {
                        utility::UuidActorVector medias;
                        for (const ReadyPlaylistMedia &item : ready) {
                            if (present.count(item.id) != 0) {
                                continue; ///< Already stamped in this playlist.
                            }
                            const utility::UuidActor media = spawnVersionMedia(
                                panel,
                                ResolvedVersionPaths{item.frames_spec, item.movie_path},
                                item.name,
                                item.id,
                                rate);
                            if (media.actor()) {
                                medias.push_back(media);
                            }
                        }
                        if (medias.empty()) {
                            return;
                        }
                        panel.mail(playlist::add_media_atom_v, medias, utility::Uuid())
                            .request(playlist.actor(), caf::infinite)
                            .then(
                                [](bool) {},
                                [](const caf::error &err) {
                                    log::report("open_playlist", "add", caf::to_string(err));
                                });
                    },
                    [](const caf::error &err) {
                        log::report("open_playlist", "rate", caf::to_string(err));
                    });
        },
        [](const caf::error &err) {
            log::report("open_playlist", "list", caf::to_string(err));
        });
}

} // namespace

void openPlaylist(
    plugin::StandardPlugin &panel,
    std::int64_t playlistId,
    std::int64_t projectId,
    const std::string &playlistName) {
    if (playlistId == 0) {
        return;
    }
    createPlaylist(
        panel,
        playlistName,
        [&panel, playlistId, projectId](utility::UuidActor playlist, std::string resolvedName) {
            retrievePlaylistMedia(
                panel,
                playlistId,
                projectId,
                [&panel, playlistId, playlist, resolvedName](
                    std::vector<ReadyPlaylistMedia> ready) {
                    addResolvedPlaylistMedia(panel, playlist, ready); ///< One add after paths resolve.
                    log::done(
                        "playlist",
                        "open",
                        "id=" + std::to_string(playlistId) + " name=" + log::quoted(resolvedName) +
                            " count=" + std::to_string(ready.size()));
                },
                [playlistId](const caf::error &err) {
                    log::report(
                        "open_playlist",
                        "retrieve",
                        "playlistId=" + std::to_string(playlistId) + " " + caf::to_string(err));
                });
        },
        [playlistId](const caf::error &err) {
            log::report(
                "open_playlist",
                "create",
                "playlistId=" + std::to_string(playlistId) + " " + caf::to_string(err));
        });
}

void retrieveVersionMedia(
    plugin::StandardPlugin &panel,
    const utility::JsonStore &request,
    std::function<void(ResolvedVersionPaths)> then_ok,
    std::function<void(const caf::error &)> then_err) {
    auto worker = panel.system().spawn<RetrieveVersionMediaActor, caf::detached>();
    panel.mail(request)
        .request(worker, caf::infinite)
        .then(
            [then_ok = std::move(then_ok)](const utility::JsonStore &payload) {
                if (!then_ok) {
                    return;
                }
                ResolvedVersionPaths paths;
                paths.frames_spec = payload.value("framesSpec", std::string());
                paths.movie_path = payload.value("moviePath", std::string());
                then_ok(std::move(paths));
            },
            [then_err = std::move(then_err)](const caf::error &err) {
                if (then_err) {
                    then_err(err);
                }
            });
}

RetrieveVersionMediaActor::RetrieveVersionMediaActor(caf::actor_config &cfg)
    : caf::event_based_actor(cfg) {}

const char *RetrieveVersionMediaActor::name() const { return "RetrieveVersionMediaActor"; }

caf::behavior RetrieveVersionMediaActor::make_behavior() {
    return {
        [](const utility::JsonStore &request) -> utility::JsonStore {
            ResolvedVersionPaths paths;
            try {
                const std::int64_t versionId = request.value("versionId", std::int64_t{0});
                const std::int64_t projectId = request.value("projectId", std::int64_t{0});
                std::string frameRange = request.value("frameRange", std::string());
                std::string frames = request.value("frames", std::string());
                std::string movie = request.value("movie", std::string());
                std::string uploaded = request.value("uploadedMovie", std::string());
                const bool pathsKnown = request.value("pathsKnown", false);
                if (!pathsKnown && frames.empty() && movie.empty()) {
                    const std::vector<poco::VersionListElement> rows =
                        dal::findVersionListElementsByIds({versionId});
                    if (!rows.empty()) {
                        frames = rows.front().frames;
                        movie = rows.front().movie;
                        if (frameRange.empty()) {
                            frameRange = rows.front().frame_range;
                        }
                    }
                }
                if (needsSignedMovieUrl(frames, movie, frameRange, versionId, projectId) &&
                    uploaded.empty()) {
                    const std::vector<poco::VersionTranscodedMedia> rows =
                        dal::findVersionTranscodedMovies({versionId});
                    if (!rows.empty()) {
                        uploaded = rows.front().uploaded_movie;
                    }
                }
                paths = resolveVersionPaths(
                    versionId, projectId, frameRange, frames, movie, uploaded);
            } catch (const std::exception &caught) {
                log::failure(caught); ///< A failed retrieve must not take the panel down.
            }
            return utility::JsonStore(
                {{"framesSpec", paths.frames_spec}, {"moviePath", paths.movie_path}});
        },
    };
}

void retrieveVersionsForPlaylist(
    plugin::StandardPlugin &panel,
    std::int64_t playlistId,
    std::function<void(std::vector<poco::PlaylistVersionLink>)> then_ok,
    std::function<void(const caf::error &)> then_err) {
    const utility::JsonStore request(nlohmann::json{{"playlistId", playlistId}});
    auto worker = panel.system().spawn<RetrieveVersionsForPlaylistActor, caf::detached>();
    panel.mail(request)
        .request(worker, caf::infinite)
        .then(
            [then_ok = std::move(then_ok)](const utility::JsonStore &payload) {
                if (!then_ok) {
                    return;
                }
                std::vector<poco::PlaylistVersionLink> versions;
                const auto &rows = payload.value("versions", nlohmann::json::array());
                if (rows.is_array()) {
                    versions.reserve(rows.size());
                    for (const auto &row : rows) {
                        if (!row.is_object()) {
                            continue;
                        }
                        poco::PlaylistVersionLink link;
                        link.id = row.value("id", std::int64_t{0});
                        link.name = row.value("name", std::string());
                        versions.push_back(std::move(link));
                    }
                }
                then_ok(std::move(versions));
            },
            [then_err = std::move(then_err)](const caf::error &err) {
                if (then_err) {
                    then_err(err);
                }
            });
}

RetrieveVersionsForPlaylistActor::RetrieveVersionsForPlaylistActor(caf::actor_config &cfg)
    : caf::event_based_actor(cfg) {}

const char *RetrieveVersionsForPlaylistActor::name() const {
    return "RetrieveVersionsForPlaylistActor";
}

caf::behavior RetrieveVersionsForPlaylistActor::make_behavior() {
    return {
        [](const utility::JsonStore &request) -> utility::JsonStore {
            nlohmann::json versions = nlohmann::json::array();
            try {
                const std::int64_t playlistId = request.value("playlistId", std::int64_t{0});
                const std::vector<poco::PlaylistVersionLink> links =
                    dal::findPlaylistVersionLinks(playlistId);
                for (const poco::PlaylistVersionLink &link : links) {
                    versions.push_back({{"id", link.id}, {"name", link.name}});
                }
            } catch (const std::exception &caught) {
                log::failure(caught); ///< A failed retrieve must not take the panel down.
            }
            return utility::JsonStore(nlohmann::json{{"versions", std::move(versions)}});
        },
    };
}

} // namespace xstudio::mikros_shotbrowser
