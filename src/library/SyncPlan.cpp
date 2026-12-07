#include "library/SyncPlan.h"

#include "media/TagReader.h"

#include "media/Transcoder.h"

#include <QCoreApplication>
#include <QHash>
#include <QSet>

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace mampod {
namespace {

QString folded(const QString& s) {
    return s.trimmed().toCaseFolded();
}

// The same rules as adding songs and rebuilding: same artist and title, or
// same artist, album and track number, with nearly the same length.
QString titleKey(const Track& t) {
    if (t.title.trimmed().isEmpty()) return {};
    return folded(t.artist) + u'\x1f' + folded(t.title);
}

QString trackKey(const Track& t) {
    if (t.album.trimmed().isEmpty() || t.trackNumber <= 0) return {};
    return folded(t.artist) + u'\x1f' + folded(t.album) + u'\x1f' + QString::number(t.trackNumber);
}

bool selectedBy(const Track& t, const QSet<QString>& artists, const QSet<QString>& albums, const QSet<QString>& genres) {
    if (!artists.isEmpty() && (artists.contains(folded(t.artist)) || artists.contains(folded(t.albumArtist))))
        return true;
    if (!albums.isEmpty() &&
        albums.contains(SyncSettings::albumKey(t.albumArtist.isEmpty() ? t.artist : t.albumArtist, t.album)))
        return true;
    return !genres.isEmpty() && genres.contains(folded(t.genre));
}

// Tag fields whose library and iPod values differ.
QHash<TrackField, QVariant> differingFields(const Track& lib, const Track& ipod) {
    QHash<TrackField, QVariant> fields;
    auto text = [&](TrackField field, const QString& a, const QString& b) {
        if (a != b) fields.insert(field, a);
    };
    auto number = [&](TrackField field, int a, int b) {
        if (a != b) fields.insert(field, a);
    };
    text(TrackField::Title, lib.title, ipod.title);
    text(TrackField::Artist, lib.artist, ipod.artist);
    text(TrackField::AlbumArtist, lib.albumArtist, ipod.albumArtist);
    text(TrackField::Album, lib.album, ipod.album);
    text(TrackField::Genre, lib.genre, ipod.genre);
    text(TrackField::Composer, lib.composer, ipod.composer);
    text(TrackField::Comment, lib.comment, ipod.comment);
    number(TrackField::Year, lib.year, ipod.year);
    number(TrackField::TrackNumber, lib.trackNumber, ipod.trackNumber);
    number(TrackField::TrackCount, lib.trackCount, ipod.trackCount);
    number(TrackField::DiscNumber, lib.discNumber, ipod.discNumber);
    number(TrackField::DiscCount, lib.discCount, ipod.discCount);
    if (lib.compilation != ipod.compilation) fields.insert(TrackField::Compilation, lib.compilation);
    return fields;
}

void planPlaylists(SyncPlan& plan, const IpodSnapshot& library, const IpodSnapshot& ipod,
                   const SyncSettings& settings, const QList<SyncPlaylistLink>& links, bool firstSync) {
    using Kind = SyncPlaylistChange::Kind;
    QHash<quint64, const Playlist*> syncableOnIpod;
    QHash<QString, QList<const Playlist*>> candidatesByName;
    for (const Playlist& playlist : ipod.playlists) {
        if (playlist.kind == Playlist::Kind::Normal || playlist.kind == Playlist::Kind::Smart)
            syncableOnIpod.insert(playlist.id, &playlist);
    }
    // Manual: nothing automatic. Playlists an earlier sync made stay as they
    // are (and stay managed, for when the mode changes back).
    if (settings.mode == SyncMode::Manual) {
        for (const auto& link : links) {
            if (syncableOnIpod.contains(link.ipodPlaylistId)) plan.retainedPlaylists.append(link);
        }
        return;
    }
    QHash<quint64, const Playlist*> managedByLibrary;
    QSet<quint64> managed;
    for (const auto& link : links) {
        managed.insert(link.ipodPlaylistId);
        if (link.libraryPlaylistId && syncableOnIpod.contains(link.ipodPlaylistId))
            managedByLibrary.insert(link.libraryPlaylistId, syncableOnIpod.value(link.ipodPlaylistId));
    }
    if (firstSync) {
        for (const Playlist& playlist : ipod.playlists) {
            if (syncableOnIpod.contains(playlist.id) && !managed.contains(playlist.id))
                candidatesByName[playlist.name].append(&playlist);
        }
    }

    QSet<quint64> kept;
    const QSet<quint64> chosen(settings.playlists.begin(), settings.playlists.end());
    QHash<quint64, const Playlist*> selected;
    for (const auto& playlist : library.playlists) {
        if ((playlist.kind == Playlist::Kind::Normal || playlist.kind == Playlist::Kind::Smart) &&
            (settings.mode != SyncMode::Selected || chosen.contains(playlist.id)))
            selected.insert(playlist.id, &playlist);
    }
    const auto linkedRules = [&](SmartRules rules) -> std::optional<SmartRules> {
        for (auto& rule : rules.rules) {
            if (rule.field != SmartField::Playlist) continue;
            const auto* playlist = managedByLibrary.value(quint64(rule.value));
            if (!playlist) return {};
            rule.value = static_cast<qint64>(playlist->id);
        }
        return rules;
    };
    const auto reaches = [&](auto&& self, quint64 from, quint64 target, QSet<quint64>& seen) -> bool {
        if (from == target) return true;
        const auto* playlist = selected.value(from);
        if (!playlist || !playlist->rules || seen.contains(from)) return false;
        seen.insert(from);
        for (const auto& rule : playlist->rules->rules)
            if (rule.field == SmartField::Playlist && self(self, quint64(rule.value), target, seen)) return true;
        return false;
    };
    QSet<quint64> pending(plan.add.begin(), plan.add.end());
    for (const SyncLink& link : std::as_const(plan.updateFiles)) pending.insert(link.libraryTrackId);

    for (const Playlist& playlist : library.playlists) {
        if (!selected.contains(playlist.id)) continue;

        const Playlist* current = managedByLibrary.value(playlist.id);
        Kind kind = current ? Kind::Update : Kind::Create;
        if (!current && firstSync) {
            QSet<quint64> memberIds;
            for (int index : playlist.trackIndexes) {
                if (const quint64 id = plan.ipodTracksByLibrary.value(library.tracks[index].id))
                    memberIds.insert(id);
            }
            for (const Playlist* candidate : candidatesByName.value(playlist.name)) {
                if (candidate->kind != playlist.kind || kept.contains(candidate->id)) continue;
                qsizetype overlap = 0;
                for (int index : candidate->trackIndexes)
                    overlap += memberIds.contains(ipod.tracks[index].id);
                if (candidate->trackIndexes.isEmpty() ? !playlist.trackIndexes.isEmpty()
                                                     : overlap * 2 < candidate->trackIndexes.size())
                    continue;
                if (current) {
                    current = nullptr;
                    break;
                }
                current = candidate;
            }
            if (current) kind = Kind::Adopt;
        }

        SyncPlaylistChange change{kind, {current ? current->id : 0, playlist.id}, playlist.name, {}};
        // A limit picks from every song on the iPod. Unless the iPod holds
        // exactly the library, it would pick different songs than here.
        const bool sameSongs = settings.mode == SyncMode::Everything && plan.keepUnknown == 0;
        if (playlist.rules && playlist.rules->limit && !sameSongs) {
            change.smartFallbackReason = playlist.rules->limitSort == SmartLimitSort::Random
                ? QCoreApplication::translate("SyncPlan", "A random selection would differ on the iPod")
                : QCoreApplication::translate("SyncPlan",
                      "Its limit would also pick from songs on the iPod that aren't synced from this library");
        } else if (playlist.rules) {
            change.rules = playlist.rules;
            change.rules->liveUpdate = true;
            for (auto& rule : change.rules->rules) {
                if (isDateField(rule.field) && rule.op == SmartOp::Is) {
                    const QDate day = QDateTime::fromMSecsSinceEpoch(rule.value).date();
                    rule.op = SmartOp::InRange;
                    rule.value = day.startOfDay().toMSecsSinceEpoch();
                    rule.to = day.addDays(1).startOfDay().addSecs(-1).toMSecsSinceEpoch();
                }
                if (isDateField(rule.field) && rule.op == SmartOp::IsNot) {
                    change.smartFallbackReason = QCoreApplication::translate("SyncPlan",
                        "The iPod cannot match a whole day with this date rule");
                    change.rules.reset();
                    break;
                }
                if (rule.field != SmartField::Playlist) continue;
                const quint64 target = quint64(rule.value);
                QSet<quint64> seen;
                if (!selected.contains(target)) {
                    change.smartFallbackReason = QCoreApplication::translate("SyncPlan",
                        "A referenced playlist is unavailable on the iPod");
                } else if (reaches(reaches, target, playlist.id, seen)) {
                    change.smartFallbackReason = QCoreApplication::translate("SyncPlan",
                        "Playlist rules refer to each other in a cycle");
                }
                if (!change.smartFallbackReason.isEmpty()) {
                    change.rules.reset();
                    break;
                }
            }
        }
        QList<quint64> wantedIds;
        for (int index : playlist.trackIndexes) {
            const quint64 libraryId = library.tracks[index].id;
            change.libraryTrackIds.append(libraryId);
            if (pending.contains(libraryId)) wantedIds.append(0);  // the copy has no iPod id yet
            else if (const quint64 id = plan.ipodTracksByLibrary.value(libraryId)) wantedIds.append(id);
        }
        if (current) {
            kept.insert(current->id);
            if (kind == Kind::Update && current->name == playlist.name) {
                QList<quint64> currentIds;
                for (int index : current->trackIndexes) currentIds.append(ipod.tracks[index].id);
                const bool sameRules = change.rules
                    ? current->rules && linkedRules(*change.rules) == current->rules
                    : current->kind == Playlist::Kind::Normal;
                if (sameRules && (change.rules || currentIds == wantedIds)) {
                    plan.retainedPlaylists.append(change.link);
                    continue;
                }
            }
        }
        plan.playlists.append(change);
    }

    for (const auto& link : links) {
        const Playlist* current = syncableOnIpod.value(link.ipodPlaylistId);
        if (current && !kept.contains(current->id))
            plan.playlists.append({Kind::Remove, link, current->name, {}});
    }
}

}  // namespace

QString SyncSettings::albumKey(const QString& artist, const QString& album) {
    return folded(artist) + u'\x1f' + folded(album);
}

AddOptions SyncSettings::addOptions(AddOptions defaults) const {
    defaults.losslessAacBitrateKbps = convertLosslessToAac ? losslessAacBitrateKbps : 0;
    return defaults;
}

qint64 estimatedSizeOnIpod(const Track& t, const AddOptions& options) {
    const auto conversion = Transcoder::conversionFor(t.localPath, t.fileType, t.sampleRate, options);
    if (conversion.target != AudioTarget::Aac) return t.sizeBytes;
    const qint64 aac = qint64(conversion.bitrateKbps) * t.lengthMs / 8;
    return aac > 0 ? aac + 64 * 1024 : t.sizeBytes;  // plus artwork and headers
}

SyncPlan buildSyncPlan(const IpodSnapshot& library, const IpodSnapshot& ipod, const SyncSettings& settings,
                       const QList<SyncLink>& links, const AddOptions& options,
                       const QList<SyncPlaylistLink>& playlistLinks, bool firstSync) {
    SyncPlan plan;
    plan.freeBytes = ipod.device.freeBytes;
    const AddOptions transferOptions = settings.addOptions(options);
    const auto losslessAacBitrate = [&](const Track& track) {
        if (transferOptions.losslessAacBitrateKbps && Transcoder::isLossless(track.localPath, track.fileType))
            return transferOptions.losslessAacBitrateKbps;
        return 0;
    };

    QHash<quint64, int> libraryIndex;
    for (int i = 0; i < library.tracks.size(); ++i) libraryIndex.insert(library.tracks[i].id, i);
    QHash<quint64, int> ipodIndex;
    for (int i = 0; i < ipod.tracks.size(); ++i) ipodIndex.insert(ipod.tracks[i].id, i);

    // Links to songs still on the iPod.
    QHash<quint64, SyncLink> linkByIpod;
    QHash<quint64, quint64> ipodByLibrary;
    for (const SyncLink& link : links) {
        if (!ipodIndex.contains(link.ipodTrackId)) continue;
        linkByIpod.insert(link.ipodTrackId, link);
        if (link.libraryTrackId && libraryIndex.contains(link.libraryTrackId))
            ipodByLibrary.insert(link.libraryTrackId, link.ipodTrackId);
    }

    // 1. Wanted library songs, in library order.
    QList<int> wanted;
    switch (settings.mode) {
    case SyncMode::Manual:
        // Only what's already linked; those are kept up to date.
        for (int i = 0; i < library.tracks.size(); ++i) {
            if (ipodByLibrary.contains(library.tracks[i].id)) wanted.append(i);
        }
        break;
    case SyncMode::Everything:
        for (int i = 0; i < library.tracks.size(); ++i) wanted.append(i);
        break;
    case SyncMode::Selected: {
        QSet<quint64> fromPlaylists;
        const QSet<quint64> chosen(settings.playlists.begin(), settings.playlists.end());
        for (const Playlist& p : library.playlists) {
            if ((p.kind != Playlist::Kind::Normal && p.kind != Playlist::Kind::Smart) || !chosen.contains(p.id)) continue;
            for (int index : p.trackIndexes) fromPlaylists.insert(library.tracks.value(index).id);
        }
        QSet<QString> artists, albums, genres;
        for (const QString& a : settings.artists) artists.insert(folded(a));
        for (const QString& a : settings.albums) albums.insert(a);
        for (const QString& g : settings.genres) genres.insert(folded(g));
        for (int i = 0; i < library.tracks.size(); ++i) {
            const Track& t = library.tracks[i];
            if (fromPlaylists.contains(t.id) || selectedBy(t, artists, albums, genres)) wanted.append(i);
        }
        break;
    }
    }

    // 2. Unlinked iPod songs, indexed for adoption.
    QHash<QString, QList<int>> unlinkedByTitle, unlinkedByTrack;
    for (int i = 0; i < ipod.tracks.size(); ++i) {
        const Track& t = ipod.tracks[i];
        if (t.missing || linkByIpod.contains(t.id)) continue;
        if (const QString key = titleKey(t); !key.isEmpty()) unlinkedByTitle[key].append(i);
        if (const QString key = trackKey(t); !key.isEmpty()) unlinkedByTrack[key].append(i);
    }
    QSet<quint64> adopted;  // iPod track ids
    auto findAdoptable = [&](const Track& lib) -> int {
        const QString album = folded(lib.album);
        auto pick = [&](const QList<int>& candidates, qint64 tolerance) {
            int best = -1;
            int bestScore = -1;
            for (int i : candidates) {
                const Track& t = ipod.tracks[i];
                if (adopted.contains(t.id) || std::abs(t.lengthMs - lib.lengthMs) > tolerance) continue;
                const int score = 4 * (!album.isEmpty() && album == folded(t.album))
                                + 2 * (lib.discNumber > 0 && lib.discNumber == t.discNumber)
                                + (lib.trackNumber > 0 && lib.trackNumber == t.trackNumber);
                if (score > bestScore) {
                    best = i;
                    bestScore = score;
                } else if (score == bestScore) {
                    best = -1;
                }
            }
            return std::pair{best, bestScore >= 0};
        };
        const auto [byTitle, hasTitleMatch] = pick(unlinkedByTitle.value(titleKey(lib)), 3000);
        if (hasTitleMatch) return byTitle;
        return pick(unlinkedByTrack.value(trackKey(lib)), 2000).first;
    };

    auto planStats = [&](const Track& lib, const Track& onIpod, const SyncLink& link, bool refreshArtwork) {
        QHash<TrackField, QVariant> fields;
        if (lib.playCount != onIpod.playCount) fields.insert(TrackField::PlayCount, lib.playCount);
        if (lib.skipCount != onIpod.skipCount) fields.insert(TrackField::SkipCount, lib.skipCount);
        if (lib.rating != onIpod.rating) fields.insert(TrackField::Rating, lib.rating);
        if (!fields.isEmpty()) plan.updateStats.append({{onIpod.id}, fields, {}, false, {}});
        if (!fields.isEmpty() || refreshArtwork) plan.statsLinks.append(link);
    };

    auto planInfo = [&](const Track& lib, const Track& onIpod, bool refreshArtwork) {
        auto fields = differingFields(lib, onIpod);
        const quint32 soundCheck = soundCheckValue(lib.volumeGainDb);
        // A song with no library gain can retain its existing iPod adjustment.
        if (options.setSoundCheck && soundCheck != 0 && soundCheck != onIpod.soundCheck)
            fields.insert(TrackField::SoundCheck, soundCheck);
        if (!fields.isEmpty() || refreshArtwork)
            plan.updateInfo.append({{onIpod.id}, fields, {}, false, refreshArtwork ? lib.localPath : QString()});
    };

    // 3. Each wanted song: already there, adoptable, or to add.
    QSet<quint64> keptIpod;  // iPod songs that stay
    for (int li : std::as_const(wanted)) {
        const Track& lib = library.tracks[li];
        if (const quint64 ipodId = ipodByLibrary.value(lib.id)) {
            keptIpod.insert(ipodId);
            const SyncLink& link = linkByIpod[ipodId];
            const Track& onIpod = ipod.tracks[ipodIndex.value(ipodId)];
            const bool policyChanged = losslessAacBitrate(lib) != link.losslessAacBitrateKbps;
            if (!lib.missing && (policyChanged || onIpod.missing || lib.sizeBytes != link.sourceSize ||
                                 lib.sourceModifiedMs != link.sourceModifiedMs)) {
                plan.updateFiles.append(link);
                if (policyChanged && Transcoder::isLossless(lib.localPath, lib.fileType)) {
                    const auto conversion = Transcoder::conversionFor(lib.localPath, lib.fileType, lib.sampleRate,
                                                                      transferOptions);
                    plan.conversionUpdates.insert(lib.id, conversion.target == AudioTarget::Aac);
                }
            } else if (onIpod.missing) {
                plan.missing.append(lib.id);
            } else {
                plan.ipodTracksByLibrary.insert(lib.id, ipodId);
                const bool refreshArtwork = link.artworkChanged && !lib.missing;
                planStats(lib, onIpod, link, refreshArtwork);
                planInfo(lib, onIpod, refreshArtwork);
            }
            continue;
        }
        if (const int found = findAdoptable(lib); found >= 0) {
            const Track& onIpod = ipod.tracks[found];
            adopted.insert(onIpod.id);
            keptIpod.insert(onIpod.id);
            // The iPod's plays aren't in the library yet: a zero baseline
            // brings them over at the next import, instead of this sync
            // overwriting them. The rating baseline is the library's, so a
            // different rating on the iPod counts as changed there and wins.
            plan.adopt.append({onIpod.id, lib.id, lib.sizeBytes, lib.sourceModifiedMs, 0, 0, lib.rating});
            if (!lib.missing && losslessAacBitrate(lib) > 0) {
                plan.updateFiles.append(plan.adopt.last());
                plan.conversionUpdates.insert(lib.id, true);
                continue;
            }
            plan.ipodTracksByLibrary.insert(lib.id, onIpod.id);
            planInfo(lib, onIpod, false);
            continue;
        }
        if (lib.missing) {
            plan.missing.append(lib.id);
            continue;
        }
        plan.add.append(lib.id);
        const qint64 size = estimatedSizeOnIpod(lib, transferOptions);
        plan.bytesToAdd += size;
        if (Transcoder::conversionFor(lib.localPath, lib.fileType, lib.sampleRate, transferOptions).target ==
            AudioTarget::Aac)
            plan.addAsAac.append(lib.id);
        if (losslessAacBitrate(lib) > 0)
            plan.conversionBytesSaved += estimatedSizeOnIpod(lib, options) - size;
    }

    // 4. iPod songs that aren't wanted.
    for (const Track& t : ipod.tracks) {
        if (keptIpod.contains(t.id)) continue;
        if (linkByIpod.contains(t.id)) {
            // Copied from the library. In Manual mode, a song removed from the
            // library stays on the iPod (the user put it there by hand).
            if (settings.mode == SyncMode::Manual) continue;
            plan.remove.append(t.id);
            if (!t.missing) plan.bytesToRemove += t.sizeBytes;
        } else if (settings.removeUnknown && settings.mode != SyncMode::Manual) {
            plan.removeUnknown.append(t.id);
            if (!t.missing) plan.bytesToRemove += t.sizeBytes;
        } else {
            ++plan.keepUnknown;
            plan.keptUnknownIds.append(t.id);
        }
    }
    // Removals free space before transfers. Old copies in a replacement batch
    // stay on disk until the database write commits that batch. A time limit
    // can end a batch early, so allow for any window of up to kSyncBatchSize.
    qint64 net = -plan.bytesToRemove;
    qint64 pendingRetiredBytes = 0;
    QList<qint64> retired;
    auto accountForTransfer = [&](qint64 added, qint64 removed) {
        retired.append(removed);
        pendingRetiredBytes += removed;
        if (retired.size() > kSyncBatchSize) pendingRetiredBytes -= retired.takeFirst();
        net += added - removed;
        plan.peakBytesNeeded = std::max(plan.peakBytesNeeded, net + pendingRetiredBytes + kTransferFreeSpaceMargin);
    };
    for (const SyncLink& link : std::as_const(plan.updateFiles)) {
        const Track& oldCopy = ipod.tracks[ipodIndex.value(link.ipodTrackId)];
        const qint64 oldSize = oldCopy.missing ? 0 : oldCopy.sizeBytes;
        plan.bytesToRemove += oldSize;
        const qint64 size = estimatedSizeOnIpod(library.tracks[libraryIndex.value(link.libraryTrackId)],
                                                transferOptions);
        plan.bytesToAdd += size;
        accountForTransfer(size, oldSize);
        if (plan.conversionUpdates.contains(link.libraryTrackId))
            plan.conversionBytesSaved += (oldCopy.missing ? 0 : oldCopy.sizeBytes) - size;
    }
    for (quint64 id : std::as_const(plan.add))
        accountForTransfer(estimatedSizeOnIpod(library.tracks[libraryIndex.value(id)], transferOptions), 0);
    planPlaylists(plan, library, ipod, settings, playlistLinks, firstSync);
    return plan;
}

namespace {

const Track* libraryTrack(const IpodSnapshot& library, quint64 id) {
    const int index = library.indexOf(id);
    return index >= 0 ? &library.tracks[index] : nullptr;
}

}  // namespace

SyncJob makeSyncJob(const SyncPlan& plan, const IpodSnapshot& library, const QString& deviceKey,
                    const AddOptions& options) {
    SyncJob job;
    job.deviceKey = deviceKey;
    job.options = options;
    // The plan already decided what's a duplicate.
    job.options.skipDuplicates = false;
    job.removeTracks = plan.remove + plan.removeUnknown;
    job.edits = plan.updateInfo + plan.updateStats;
    job.statsLinks = plan.statsLinks;
    job.playlists = plan.playlists;
    job.retainedPlaylists = plan.retainedPlaylists;
    job.ipodTracksByLibrary = plan.ipodTracksByLibrary;
    auto addition = [&](quint64 libraryId) {
        if (const Track* t = libraryTrack(library, libraryId))
            job.additions.append({t->id, t->localPath, t->sizeBytes, t->sourceModifiedMs,
                                  t->playCount, t->skipCount, t->rating, t->added, t->lastPlayed, t->lastSkipped,
                                  t->volumeGainDb});
    };
    for (SyncLink link : plan.updateFiles) {
        if (const Track* t = libraryTrack(library, link.libraryTrackId)) {
            link.sourceSize = t->sizeBytes;
            link.sourceModifiedMs = t->sourceModifiedMs;
            job.replacements.append({t->localPath, link, t->volumeGainDb});
            job.ipodTracksByLibrary.insert(t->id, link.ipodTrackId);
        }
    }
    for (quint64 id : plan.add) addition(id);
    return job;
}

}  // namespace mampod
