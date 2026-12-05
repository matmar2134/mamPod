#include "AlbumInfoLookup.h"
#include "MusicBrainz.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QRegularExpression>
#include <QSet>
#include <QUrlQuery>

#include <algorithm>

namespace mampod {

namespace {

bool isVariousArtists(const QString& artist) {
    return artist.compare(QStringLiteral("Various Artists"), Qt::CaseInsensitive) == 0;
}

bool validId(const QString& id) {
    static const QRegularExpression pattern(
        QStringLiteral("^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$"));
    return pattern.match(id).hasMatch();
}

int releaseYear(const QJsonObject& release) {
    const int firstYear = release.value("release-group").toObject().value("first-release-date")
                              .toString().left(4).toInt();
    return firstYear > 0 ? firstYear : release.value("date").toString().left(4).toInt();
}

bool isAudio(const QString& format) {
    const QString key = format.toCaseFolded();
    return !key.contains("dvd") && !key.contains("blu-ray") && !key.contains("video")
        && key != "vhs" && key != "betamax" && key != "laserdisc" && key != "ced"
        && key != "umd";
}

int trackFit(int tracks, qsizetype wanted) {
    return tracks == wanted ? 2 : tracks > wanted ? 1 : 0;
}

int releaseScore(const QJsonObject& release, const AlbumInfoQuery& album, int trackCount, int score) {
    // Each criterion outweighs all criteria that follow it.
    const bool exactTitle = musicbrainz::titleKey(release.value("title").toString())
        == musicbrainz::titleKey(album.album);
    const bool sameYear = album.year > 0 && releaseYear(release) == album.year;
    const bool official = release.value("status").toString() == "Official";
    return 1212 * exactTitle + 404 * trackFit(trackCount, album.songs.size())
        + 202 * sameYear + 101 * official + std::clamp(score, 0, 100);
}

int searchTrackCount(const QJsonObject& release) {
    const auto media = release.value("media").toArray();
    if (media.isEmpty())
        return release.value("track-count").toInt();
    int tracks = 0;
    for (const auto& item : media) {
        const auto medium = item.toObject();
        if (isAudio(medium.value("format").toString()))
            tracks += medium.value("track-count").toInt();
    }
    return tracks;
}

QString artistCredit(const QJsonObject& entity) {
    QString artist;
    const auto credits = entity.value("artist-credit").toArray();
    for (const auto& credit : credits) {
        const auto item = credit.toObject();
        artist += item.value("name").toString(item.value("artist").toObject().value("name").toString());
        artist += item.value("joinphrase").toString();
    }
    return artist;
}

QString bestGenre(const QJsonObject& entity) {
    QString name;
    int count = -1;
    const auto genres = entity.value("genres").toArray();
    for (const auto& item : genres) {
        const auto genre = item.toObject();
        const auto candidate = genre.value("name").toString();
        const int votes = genre.value("count").toInt();
        if (!candidate.isEmpty() && votes > count) {
            name = candidate;
            count = votes;
        }
    }

    bool start = true;
    for (auto& ch : name) {
        if (ch.isLetter())
            ch = start ? ch.toUpper() : ch.toLower();
        start = ch.isSpace() || ch == u'-' || ch == u'&' || ch == u'/';
    }
    return name;
}

ReleaseInfo parseRelease(const QJsonObject& object) {
    ReleaseInfo release;
    const auto group = object.value("release-group").toObject();
    release.id = object.value("id").toString();
    release.releaseGroupId = group.value("id").toString();
    release.title = object.value("title").toString();
    release.artist = artistCredit(object);
    release.year = releaseYear(object);
    release.date = object.value("date").toString();
    release.country = object.value("country").toString();
    release.disambiguation = object.value("disambiguation").toString();
    release.compilation = isVariousArtists(release.artist)
        || group.value("secondary-types").toArray().contains("Compilation");
    release.genre = bestGenre(object);
    if (release.genre.isEmpty())
        release.genre = bestGenre(group);

    QList<QJsonObject> media;
    for (const auto& item : object.value("media").toArray())
        media.append(item.toObject());
    std::stable_sort(media.begin(), media.end(), [](const auto& a, const auto& b) {
        return a.value("position").toInt() < b.value("position").toInt();
    });

    QList<QPair<QString, int>> formats;
    for (const auto& medium : media) {
        const auto format = medium.value("format").toString();
        if (!format.isEmpty()) {
            if (!formats.isEmpty() && formats.last().first == format)
                ++formats.last().second;
            else
                formats.append({format, 1});
        }
        if (!isAudio(format))
            continue;
        ++release.discCount;
        for (const auto& item : medium.value("tracks").toArray()) {
            const auto track = item.toObject();
            const auto recording = track.value("recording").toObject();
            auto& result = release.tracks.emplaceBack();
            result.disc = release.discCount;
            result.number = track.value("position").toInt(track.value("number").toString().toInt());
            result.title = track.value("title").toString(recording.value("title").toString());
            result.artist = artistCredit(track);
            if (result.artist.isEmpty())
                result.artist = artistCredit(recording);
            result.lengthMs = track.value("length").toInteger(recording.value("length").toInteger());
        }
    }
    std::stable_sort(release.tracks.begin(), release.tracks.end(), [](const auto& a, const auto& b) {
        return a.disc == b.disc ? a.number < b.number : a.disc < b.disc;
    });

    QStringList formatLabels;
    for (const auto& [format, count] : formats)
        formatLabels.append(count > 1 ? QStringLiteral("%1\u00d7%2").arg(count).arg(format) : format);
    release.format = formatLabels.join(QStringLiteral(" + "));
    return release;
}

QString normalizedText(QString text) {
    text.replace(u'\u2018', u'\'').replace(u'\u2019', u'\'');
    text.replace(u'\u201c', u'"').replace(u'\u201d', u'"');
    text.replace(u'\u2013', u'-').replace(u'\u2014', u'-');
    static const QRegularExpression dashSpacing(QStringLiteral("\\s*-\\s*"));
    return text.simplified().replace(dashSpacing, QStringLiteral("-")).toCaseFolded();
}

QString trackTitleKey(const QString& title) {
    static const QRegularExpression suffix(QStringLiteral(
        R"(\s*(?:\([^()]*\)|\[[^\[\]]*\]|-\s*(?:\d{4}\s+)?remaster(?:ed)?(?:\s+\d{4})?)$)"));
    static const QRegularExpression feature(QStringLiteral(R"(\s*[(\[]?\b(?:feat|ft)\.?\s+.+$)"));
    QString text = normalizedText(title);
    for (auto match = suffix.match(text); match.hasMatch() && match.capturedStart() > 0;
         match = suffix.match(text))
        text.truncate(match.capturedStart());
    text.remove(feature);
    return musicbrainz::titleKey(text);
}

bool closeTitles(const QString& a, const QString& b) {
    // Allow small typos in longer titles. Short titles need an exact match.
    const auto limit = std::min<qsizetype>(a.size(), b.size()) / 7;
    if (limit == 0 || qAbs(a.size() - b.size()) > limit)
        return false;
    QList<qsizetype> row(b.size() + 1);
    for (qsizetype j = 0; j <= b.size(); ++j)
        row[j] = j;
    for (qsizetype i = 1; i <= a.size(); ++i) {
        auto diagonal = row[0];
        row[0] = i;
        for (qsizetype j = 1; j <= b.size(); ++j) {
            const auto previous = row[j];
            row[j] = std::min({row[j] + 1, row[j - 1] + 1, diagonal + (a[i - 1] != b[j - 1])});
            diagonal = previous;
        }
    }
    return row.last() <= limit;
}

int matchScore(const Track& song, const QString& songTitle, const ReleaseTrack& track,
               const QString& trackTitle, bool singleDisc) {
    const bool sameNumber = song.trackNumber > 0 && song.trackNumber == track.number;
    const bool sameDisc = song.discNumber == track.disc || (singleDisc && song.discNumber == 0);
    const bool lengthsKnown = song.lengthMs > 0 && track.lengthMs > 0;
    const auto lengthDiff = lengthsKnown ? qAbs(song.lengthMs - track.lengthMs) : 0;

    int score = 0;
    if (!songTitle.isEmpty() && songTitle == trackTitle)
        score = 100;
    else if (closeTitles(songTitle, trackTitle))
        score = 55;
    else if ((songTitle.isEmpty() || trackTitle.isEmpty()) && sameNumber && sameDisc)
        score = 35;
    else
        return 0;

    if (sameNumber)
        score += sameDisc ? 32 : 8;
    if (lengthsKnown && lengthDiff <= 3000)
        score += 10;
    if (lengthDiff > 15000)
        score -= 30;
    return score;
}

} // namespace

QString ReleaseInfo::summary() const {
    QStringList parts;
    if (year > 0)
        parts.append(QString::number(year));
    if (!format.isEmpty())
        parts.append(format);
    if (!country.isEmpty())
        parts.append(country);
    parts.append(tracks.size() == 1 ? AlbumInfoLookup::tr("1 track")
                                    : AlbumInfoLookup::tr("%1 tracks").arg(tracks.size()));
    return parts.join(QStringLiteral(" \u00b7 "));
}

QList<SongMatch> matchSongs(const QList<Track>& songs, const ReleaseInfo& release) {
    struct Pair {
        int song;
        int track;
        int score;
    };
    QList<SongMatch> matches;
    QList<Pair> pairs;
    QStringList trackTitles;
    for (const auto& track : release.tracks)
        trackTitles.append(trackTitleKey(track.title));

    for (int i = 0; i < songs.size(); ++i) {
        const auto& song = songs.at(i);
        matches.append({song.id, -1});
        const auto title = trackTitleKey(song.title);
        for (int j = 0; j < release.tracks.size(); ++j) {
            const int score = matchScore(song, title, release.tracks.at(j), trackTitles.at(j),
                                         release.discCount == 1);
            if (score >= 50)
                pairs.append({i, j, score});
        }
    }
    std::stable_sort(pairs.begin(), pairs.end(), [](const Pair& a, const Pair& b) {
        return a.score > b.score;
    });
    QSet<int> usedTracks;
    for (const auto& pair : pairs) {
        auto& match = matches[pair.song];
        if (match.trackIndex < 0 && !usedTracks.contains(pair.track)) {
            match.trackIndex = pair.track;
            usedTracks.insert(pair.track);
        }
    }
    return matches;
}

int matchedCount(const QList<SongMatch>& matches) {
    return int(std::count_if(matches.begin(), matches.end(), [](const auto& match) {
        return match.trackIndex >= 0;
    }));
}

QList<SongChanges> proposeChanges(const QList<Track>& songs, const ReleaseInfo& release,
                                  const QList<SongMatch>& matches, FillMode mode) {
    QHash<quint64, int> trackBySong;
    for (const auto& match : matches)
        trackBySong.insert(match.songId, match.trackIndex);
    QHash<int, int> tracksPerDisc;
    for (const auto& track : release.tracks)
        ++tracksPerDisc[track.disc];

    QList<SongChanges> proposals;
    const bool everything = mode == FillMode::Everything;
    for (const auto& song : songs) {
        SongChanges proposal{song.id, {}};
        const auto text = [&](TrackField field, const QString& oldValue, const QString& newValue) {
            const auto oldKey = normalizedText(oldValue);
            const auto newKey = normalizedText(newValue);
            if (!newKey.isEmpty() && oldKey != newKey && (everything || oldValue.isEmpty()))
                proposal.changes.append({field, oldValue, newValue});
        };
        const auto number = [&](TrackField field, int oldValue, int newValue) {
            if (newValue > 0 && oldValue != newValue && (everything || oldValue == 0))
                proposal.changes.append({field, oldValue, newValue});
        };
        text(TrackField::Album, song.album, release.title);
        text(TrackField::AlbumArtist, song.albumArtist, release.artist);
        number(TrackField::Year, song.year, release.year);
        if (release.discCount > 1 || song.discCount != 0)
            number(TrackField::DiscCount, song.discCount, release.discCount);
        if (song.genre.isEmpty())
            text(TrackField::Genre, song.genre, release.genre);

        const int index = trackBySong.value(song.id, -1);
        if (index >= 0 && index < release.tracks.size()) {
            const auto& track = release.tracks.at(index);
            text(TrackField::Title, song.title, track.title);
            text(TrackField::Artist, song.artist, track.artist);
            number(TrackField::TrackNumber, song.trackNumber, track.number);
            number(TrackField::TrackCount, song.trackCount, tracksPerDisc.value(track.disc));
            if (release.discCount > 1 || song.discNumber != 0)
                number(TrackField::DiscNumber, song.discNumber, track.disc);
            if (release.compilation && !song.compilation)
                proposal.changes.append({TrackField::Compilation, false, true});
        }
        if (!proposal.changes.isEmpty())
            proposals.append(std::move(proposal));
    }
    return proposals;
}

QList<TrackEdit> toEdits(const QList<SongChanges>& changes) {
    QList<TrackEdit> edits;
    for (const auto& song : changes) {
        auto& edit = edits.emplaceBack();
        edit.trackIds.append(song.songId);
        for (const auto& change : song.changes)
            edit.fields.insert(change.field, change.newValue);
    }
    return edits;
}

struct AlbumInfoLookup::Private {
    QString musicBrainz = QStringLiteral("https://musicbrainz.org");
};

AlbumInfoLookup::AlbumInfoLookup(QObject* parent) : QObject(parent), d(std::make_unique<Private>()) {
    qRegisterMetaType<QList<ReleaseInfo>>();
}

AlbumInfoLookup::~AlbumInfoLookup() = default;

void AlbumInfoLookup::setServiceUrl(const QString& musicBrainz) {
    d->musicBrainz = musicBrainz;
}

void AlbumInfoLookup::lookUp(const QList<AlbumInfoQuery>& albums) {
    QNetworkAccessManager manager;
    auto& cache = musicbrainz::installCache(manager);

    const auto fetch = [&](const QUrl& url, QString& error) {
        const auto response = musicbrainz::search(manager, cache, url, m_cancel);
        if (m_cancel)
            return QJsonObject{};
        if (response.status == 503)
            error = tr("MusicBrainz is busy. Try again in a minute.");
        else if (response.status >= 400)
            error = tr("MusicBrainz returned HTTP %1. Try again later.").arg(response.status);
        else if (response.timedOut)
            error = tr("MusicBrainz did not respond in time. Try again.");
        else if (!response.error.isEmpty())
            error = tr("Couldn't reach MusicBrainz. Check your internet connection.");
        else {
            const auto json = QJsonDocument::fromJson(response.body);
            if (json.isObject())
                return json.object();
            error = tr("MusicBrainz returned an unreadable response.");
        }
        return QJsonObject{};
    };

    for (int index = 0; index < albums.size() && !m_cancel; ++index) {
        const auto& album = albums.at(index);
        QString error;
        QString phrase = QStringLiteral("release:") + musicbrainz::lucenePhrase(album.album.trimmed());
        const QString artist = album.artist.section(u';', 0, 0).trimmed();
        if (!artist.isEmpty() && !isVariousArtists(artist))
            phrase += QStringLiteral(" AND artist:") + musicbrainz::lucenePhrase(artist);
        auto url = musicbrainz::serviceUrl(d->musicBrainz, QStringLiteral("/ws/2/release/"));
        QUrlQuery query;
        query.addQueryItem("query", QString::fromLatin1(QUrl::toPercentEncoding(phrase)));
        query.addQueryItem("fmt", "json");
        query.addQueryItem("limit", "15");
        url.setQuery(query);

        struct Candidate {
            QString id;
            int mbScore;
            int rank;
        };
        QList<Candidate> candidates;
        const auto results = fetch(url, error).value("releases").toArray();
        for (const auto& item : results) {
            const auto release = item.toObject();
            const auto id = release.value("id").toString();
            const int score = release.value("score").toVariant().toInt();
            if (validId(id))
                candidates.append({id, score, releaseScore(release, album, searchTrackCount(release), score)});
        }
        std::stable_sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
            return a.rank > b.rank;
        });

        QList<ReleaseInfo> releases;
        int fitting = 0;
        for (int i = 0; i < candidates.size() && i < 5 && fitting < 3 && !m_cancel; ++i) {
            const auto& candidate = candidates.at(i);
            auto detailUrl = musicbrainz::serviceUrl(d->musicBrainz,
                QStringLiteral("/ws/2/release/") + candidate.id);
            detailUrl.setQuery(QStringLiteral("inc=recordings+artist-credits+release-groups+genres+media&fmt=json"));
            const auto detail = fetch(detailUrl, error);
            if (detail.value("id").toString() != candidate.id)
                continue;
            auto release = parseRelease(detail);
            if (release.tracks.isEmpty())
                continue;
            if (release.genre.isEmpty() && validId(release.releaseGroupId) && !m_cancel) {
                auto groupUrl = musicbrainz::serviceUrl(d->musicBrainz,
                    QStringLiteral("/ws/2/release-group/") + release.releaseGroupId);
                groupUrl.setQuery(QStringLiteral("inc=genres&fmt=json"));
                QString genreError;
                release.genre = bestGenre(fetch(groupUrl, genreError));
            }
            release.score = releaseScore(detail, album, int(release.tracks.size()), candidate.mbScore);
            if (release.tracks.size() >= album.songs.size())
                ++fitting;
            releases.append(std::move(release));
        }
        std::stable_sort(releases.begin(), releases.end(), [](const auto& a, const auto& b) {
            return a.score > b.score;
        });
        Q_EMIT albumFound(index, releases, error);
        Q_EMIT progress(index + 1, int(albums.size()));
    }
    m_cancel = false;
    Q_EMIT finished();
}

} // namespace mampod
