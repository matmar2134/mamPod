#pragma once

#include <QList>
#include <QVector>

#include <optional>

class QDateTime;
class QJsonObject;
#include <QMetaType>
#include <QString>

namespace mampod {

// Smart playlist rules (docs/library-and-sync.md, stage 5). This is the
// subset of the iPod's own rule model (libgpod's Itdb_SPLPref/Itdb_SPLRule)
// that mamPod can evaluate in the library and write to an iPod as a live
// smart playlist. iTunes smart playlists use the same model.

enum class SmartField {
    // Text
    Title, Artist, AlbumArtist, Album, Genre, Composer, Comment, Kind,
    // Numbers
    Year, Rating, PlayCount, SkipCount, Time, Bitrate, SampleRate, TrackNumber, DiscNumber,
    // Dates
    DateAdded, LastPlayed, LastSkipped,
    // Yes/no
    Compilation,
    // Another library playlist (value: its id)
    Playlist,
};

enum class SmartOp {
    // Text
    Is, IsNot, Contains, DoesNotContain, StartsWith, EndsWith,
    // Numbers and dates (Is/IsNot also apply)
    GreaterThan, LessThan, InRange,
    // Dates only
    InTheLast, NotInTheLast,
};

enum class SmartUnit { Days, Weeks, Months };

struct SmartRule {
    SmartField field = SmartField::Artist;
    SmartOp op = SmartOp::Contains;
    QString text;        // text fields
    // Numbers: the value (and `to` for InRange). Rating is in stars (0..5),
    // Time in seconds, Bitrate in kbps, SampleRate in Hz, Compilation 0/1.
    // Dates with GreaterThan/LessThan/InRange/Is/IsNot: ms since the epoch,
    // UTC. InTheLast/NotInTheLast: `value` units of `unit`.
    // Playlist: the library playlist id (Is/IsNot only).
    qint64 value = 0;
    qint64 to = 0;
    SmartUnit unit = SmartUnit::Days;

    bool operator==(const SmartRule&) const = default;
};

enum class SmartLimitType { Songs, Minutes, Hours, MB, GB };

enum class SmartLimitSort {
    Random, Title, Album, Artist, Genre,
    MostRecentlyAdded, LeastRecentlyAdded,
    MostOftenPlayed, LeastOftenPlayed,
    MostRecentlyPlayed, LeastRecentlyPlayed,
    HighestRating, LowestRating,
};

struct SmartRules {
    bool matchAll = true;          // false: match any rule
    QList<SmartRule> rules;        // empty: every song (only useful with a limit)
    bool limit = false;
    SmartLimitType limitType = SmartLimitType::Songs;
    int limitValue = 25;
    SmartLimitSort limitSort = SmartLimitSort::Random;
    bool liveUpdate = true;        // the iPod updates it as you listen

    bool operator==(const SmartRules&) const = default;
};

// Which operators make sense for a field, in the order a rule editor lists them.
QList<SmartOp> smartOpsFor(SmartField field);
bool isTextField(SmartField field);
bool isDateField(SmartField field);

struct IpodSnapshot;
QVector<int> evaluateSmartRules(const SmartRules& rules, const IpodSnapshot& snapshot, const QDateTime& now);
void evaluateSmartPlaylists(IpodSnapshot& snapshot, const QDateTime& now);
QJsonObject smartRulesToJson(const SmartRules& rules);
std::optional<SmartRules> smartRulesFromJson(const QJsonObject& json);

}  // namespace mampod

Q_DECLARE_METATYPE(mampod::SmartRules)
