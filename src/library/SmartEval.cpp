#include "library/Track.h"

#include <itdb.h>

#include <QBitArray>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>

#include <algorithm>
#include <random>

namespace mampod {
namespace {

using Field = SmartField;
using Op = SmartOp;

template <typename E>
bool validEnum(int value, E last) {
    return value >= 0 && value <= static_cast<int>(last);
}

QStringView textValue(const Track& track, Field field) {
    switch (field) {
        case Field::Title: return track.title;
        case Field::Artist: return track.artist;
        case Field::AlbumArtist: return track.albumArtist;
        case Field::Album: return track.album;
        case Field::Genre: return track.genre;
        case Field::Composer: return track.composer;
        case Field::Comment: return track.comment;
        case Field::Kind: return track.fileType;
        default: return {};
    }
}

qint64 dateValue(const QDateTime& date) {
    return date.isValid() ? date.toMSecsSinceEpoch() : 0;
}

qint64 numberValue(const Track& track, Field field) {
    switch (field) {
        case Field::Year: return track.year;
        case Field::Rating: return track.rating;
        case Field::PlayCount: return track.playCount;
        case Field::SkipCount: return track.skipCount;
        case Field::Time: return track.lengthMs / 1000;
        case Field::Bitrate: return track.bitrateKbps;
        case Field::SampleRate: return track.sampleRate;
        case Field::TrackNumber: return track.trackNumber;
        case Field::DiscNumber: return track.discNumber;
        case Field::DateAdded: return dateValue(track.added);
        case Field::LastPlayed: return dateValue(track.lastPlayed);
        case Field::LastSkipped: return dateValue(track.lastSkipped);
        case Field::Compilation: return track.compilation;
        default: return 0;
    }
}

struct Predicate {
    SmartRule rule;
    QBitArray members;
    qint64 cutoff = 0;
    qint64 end = 0;
    bool date = false;

    bool matches(const Track& track, int index) const {
        if (rule.field == Field::Playlist)
            return !members.isEmpty() && (members.testBit(index) == (rule.op == Op::Is));
        if (isTextField(rule.field)) {
            const auto value = textValue(track, rule.field);
            constexpr auto cs = Qt::CaseInsensitive;
            switch (rule.op) {
                case Op::Is: return value.compare(rule.text, cs) == 0;
                case Op::IsNot: return value.compare(rule.text, cs) != 0;
                case Op::Contains: return value.contains(rule.text, cs);
                case Op::DoesNotContain: return !value.contains(rule.text, cs);
                case Op::StartsWith: return value.startsWith(rule.text, cs);
                case Op::EndsWith: return value.endsWith(rule.text, cs);
                default: return false;
            }
        }
        const qint64 value = numberValue(track, rule.field);
        const bool equal = date ? value >= cutoff && value < end : value == rule.value;
        switch (rule.op) {
            case Op::Is: return equal;
            case Op::IsNot: return !equal;
            case Op::GreaterThan: return value > rule.value;
            case Op::LessThan: return value < rule.value;
            case Op::InRange: return value >= std::min(rule.value, rule.to) && value <= std::max(rule.value, rule.to);
            case Op::InTheLast: return value > cutoff;
            case Op::NotInTheLast: return value <= cutoff;
            default: return false;
        }
    }
};

void applyLimit(QVector<int>& matches, const QVector<Track>& tracks, const SmartRules& rules, quint64 seed) {
    using Sort = SmartLimitSort;
    const auto sort = rules.limitSort;
    if (rules.limitValue <= 0 || !validEnum(static_cast<int>(sort), Sort::LowestRating) ||
        !validEnum(static_cast<int>(rules.limitType), SmartLimitType::GB)) {
        matches.clear();
        return;
    }
    if (sort == Sort::Random) {
        std::mt19937_64 random(seed);
        std::shuffle(matches.begin(), matches.end(), random);
    } else if (sort <= Sort::Genre) {
        const Field fields[] = {Field::Title, Field::Album, Field::Artist, Field::Genre};
        const auto field = fields[static_cast<int>(sort) - 1];
        std::sort(matches.begin(), matches.end(), [&](int a, int b) {
            const int order = textValue(tracks[a], field).compare(textValue(tracks[b], field), Qt::CaseInsensitive);
            return order == 0 ? a < b : order < 0;
        });
    } else {
        const Field fields[] = {Field::DateAdded, Field::PlayCount, Field::LastPlayed, Field::Rating};
        const int order = static_cast<int>(sort) - static_cast<int>(Sort::MostRecentlyAdded);
        std::sort(matches.begin(), matches.end(), [&](int a, int b) {
            const auto left = numberValue(tracks[a], fields[order / 2]);
            const auto right = numberValue(tracks[b], fields[order / 2]);
            return left == right ? a < b : (order % 2 ? left < right : left > right);
        });
    }

    using Limit = SmartLimitType;
    constexpr qint64 scales[] = {1, 60000, 3600000, 1024 * 1024, 1024 * 1024 * 1024};
    qint64 remaining = qint64(rules.limitValue) * scales[static_cast<int>(rules.limitType)];
    qsizetype count = 0;
    for (int index : std::as_const(matches)) {
        const auto& track = tracks[index];
        const auto type = rules.limitType;
        const qint64 cost = type == Limit::Songs ? 1 : type <= Limit::Hours ? track.lengthMs : track.sizeBytes;
        if (cost > remaining) continue;
        remaining -= std::max<qint64>(0, cost);
        matches[count++] = index;
    }
    matches.resize(count);
}

class Evaluator {
public:
    Evaluator(const IpodSnapshot& snapshot, const QDateTime& now) : snapshot(snapshot), now(now) {
        for (const auto& playlist : snapshot.playlists)
            if (playlist.id) playlists.insert(playlist.id, &playlist);
    }

    QVector<int> evaluate(const SmartRules& rules, quint64 owner) {
        QVector<Predicate> predicates;
        for (const auto& rule : rules.rules) {
            Predicate p;
            p.rule = rule;
            p.date = isDateField(rule.field);
            if (rule.field == Field::Playlist) {
                const quint64 target = static_cast<quint64>(rule.value);
                QSet<quint64> seen;
                if (playlists.contains(target) && !reaches(target, owner, seen)) p.members = membership(target);
            } else if (p.date) {
                if (rule.op == Op::InTheLast || rule.op == Op::NotInTheLast) {
                    const qint64 count = std::clamp<qint64>(rule.value, 0, 1000000);
                    const auto seconds = rule.unit == SmartUnit::Months ? ITDB_SPLACTION_LAST_MONTHS_VALUE
                        : rule.unit == SmartUnit::Weeks ? ITDB_SPLACTION_LAST_WEEKS_VALUE
                                                       : ITDB_SPLACTION_LAST_DAYS_VALUE;
                    p.cutoff = (now.toSecsSinceEpoch() - count * seconds) * 1000;
                } else if (rule.op == Op::Is || rule.op == Op::IsNot) {
                    const auto day = QDateTime::fromMSecsSinceEpoch(rule.value).date();
                    p.cutoff = day.startOfDay().toMSecsSinceEpoch();
                    p.end = day.addDays(1).startOfDay().toMSecsSinceEpoch();
                }
            }
            predicates.append(std::move(p));
        }
        QVector<int> matches;
        for (int i = 0; i < snapshot.tracks.size(); ++i) {
            const auto& track = snapshot.tracks[i];
            if (track.missing) continue;
            const auto match = [&](const Predicate& p) { return p.matches(track, i); };
            if (predicates.isEmpty() || (rules.matchAll ? std::all_of(predicates.begin(), predicates.end(), match)
                                                        : std::any_of(predicates.begin(), predicates.end(), match)))
                matches.append(i);
        }
        if (rules.limit) applyLimit(matches, snapshot.tracks, rules, owner);
        return matches;
    }

    QVector<int> playlistMatches(quint64 id) {
        const auto* playlist = playlists.value(id);
        auto found = results.constFind(id);
        if (found != results.cend()) return *found;
        auto matches = playlist->rules ? evaluate(*playlist->rules, id) : playlist->trackIndexes;
        results.insert(id, matches);
        return matches;
    }

private:
    bool reaches(quint64 from, quint64 target, QSet<quint64>& seen) const {
        if (!target) return false;
        if (from == target) return true;
        const auto* playlist = playlists.value(from);
        if (!playlist || !playlist->rules || seen.contains(from)) return false;
        seen.insert(from);
        for (const auto& rule : playlist->rules->rules)
            if (rule.field == Field::Playlist && reaches(static_cast<quint64>(rule.value), target, seen))
                return true;
        return false;
    }

    QBitArray membership(quint64 id) {
        auto found = memberships.constFind(id);
        if (found != memberships.cend()) return *found;
        QBitArray bits(snapshot.tracks.size());
        for (int index : playlistMatches(id))
            if (index >= 0 && index < bits.size()) bits.setBit(index);
        memberships.insert(id, bits);
        return bits;
    }

    const IpodSnapshot& snapshot;
    QDateTime now;
    QHash<quint64, const Playlist*> playlists;
    QHash<quint64, QVector<int>> results;
    QHash<quint64, QBitArray> memberships;
};

}  // namespace

QVector<int> evaluateSmartRules(const SmartRules& rules, const IpodSnapshot& snapshot, const QDateTime& now) {
    for (const auto& playlist : snapshot.playlists)
        if (playlist.rules && &*playlist.rules == &rules)
            return Evaluator(snapshot, now).evaluate(rules, playlist.id);
    return Evaluator(snapshot, now).evaluate(rules, 0);
}

void evaluateSmartPlaylists(IpodSnapshot& snapshot, const QDateTime& now) {
    Evaluator evaluator(snapshot, now);
    for (auto& playlist : snapshot.playlists)
        if (playlist.id && playlist.rules) playlist.trackIndexes = evaluator.playlistMatches(playlist.id);
}

QJsonObject smartRulesToJson(const SmartRules& rules) {
    // Version 1 stores enum ordinals. Keep existing ordinals stable.
    QJsonArray entries;
    for (const auto& rule : rules.rules)
        entries.append(QJsonObject{{"field", int(rule.field)}, {"op", int(rule.op)}, {"text", rule.text},
                                   {"value", QString::number(rule.value)}, {"to", QString::number(rule.to)},
                                   {"unit", int(rule.unit)}});
    return {{"version", 1}, {"matchAll", rules.matchAll}, {"rules", entries}, {"limit", rules.limit},
            {"limitType", int(rules.limitType)}, {"limitValue", rules.limitValue},
            {"limitSort", int(rules.limitSort)}, {"liveUpdate", rules.liveUpdate}};
}

std::optional<SmartRules> smartRulesFromJson(const QJsonObject& json) {
    if (json.value("version").toInt() != 1 || !json.value("rules").isArray()) return {};
    SmartRules rules;
    rules.matchAll = json.value("matchAll").toBool(true);
    rules.limit = json.value("limit").toBool();
    rules.liveUpdate = json.value("liveUpdate").toBool(true);
    const int type = json.value("limitType").toInt();
    const int sort = json.value("limitSort").toInt();
    if (rules.limit && (!validEnum(type, SmartLimitType::GB) || !validEnum(sort, SmartLimitSort::LowestRating)))
        return {};
    if (validEnum(type, SmartLimitType::GB)) rules.limitType = SmartLimitType(type);
    if (validEnum(sort, SmartLimitSort::LowestRating)) rules.limitSort = SmartLimitSort(sort);
    rules.limitValue = json.value("limitValue").toInt(25);
    for (const auto& entry : json.value("rules").toArray()) {
        const auto object = entry.toObject();
        const int field = object.value("field").toInt(-1);
        const int op = object.value("op").toInt(-1);
        const int unit = object.value("unit").toInt();
        if (!validEnum(field, Field::Playlist) || !validEnum(op, Op::NotInTheLast)
            || !validEnum(unit, SmartUnit::Months) || !smartOpsFor(Field(field)).contains(Op(op))) return {};
        bool valueOk = false;
        bool toOk = false;
        const auto value = object.value("value").toString().toLongLong(&valueOk);
        const auto to = object.value("to").toString().toLongLong(&toOk);
        if (!valueOk || !toOk) return {};
        rules.rules.append({Field(field), Op(op), object.value("text").toString(), value, to, SmartUnit(unit)});
    }
    return rules;
}

}  // namespace mampod
