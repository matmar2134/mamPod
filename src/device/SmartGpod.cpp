#include "device/SmartGpod.h"

#include <itdb.h>

#include <QtEndian>

#include <algorithm>
#include <iterator>
#include <limits>
#include <memory>
#include <vector>

namespace mampod {
namespace {

constexpr quint32 fields[] = {
    ITDB_SPLFIELD_SONG_NAME,
    ITDB_SPLFIELD_ARTIST,
    ITDB_SPLFIELD_ALBUMARTIST,
    ITDB_SPLFIELD_ALBUM,
    ITDB_SPLFIELD_GENRE,
    ITDB_SPLFIELD_COMPOSER,
    ITDB_SPLFIELD_COMMENT,
    ITDB_SPLFIELD_KIND,
    ITDB_SPLFIELD_YEAR,
    ITDB_SPLFIELD_RATING,
    ITDB_SPLFIELD_PLAYCOUNT,
    ITDB_SPLFIELD_SKIPCOUNT,
    ITDB_SPLFIELD_TIME,
    ITDB_SPLFIELD_BITRATE,
    ITDB_SPLFIELD_SAMPLE_RATE,
    ITDB_SPLFIELD_TRACKNUMBER,
    ITDB_SPLFIELD_DISC_NUMBER,
    ITDB_SPLFIELD_DATE_ADDED,
    ITDB_SPLFIELD_LAST_PLAYED,
    ITDB_SPLFIELD_LAST_SKIPPED,
    ITDB_SPLFIELD_COMPILATION,
    ITDB_SPLFIELD_PLAYLIST,
};
constexpr quint32 limitSorts[] = {
    ITDB_LIMITSORT_RANDOM,
    ITDB_LIMITSORT_SONG_NAME,
    ITDB_LIMITSORT_ALBUM,
    ITDB_LIMITSORT_ARTIST,
    ITDB_LIMITSORT_GENRE,
    ITDB_LIMITSORT_MOST_RECENTLY_ADDED,
    ITDB_LIMITSORT_LEAST_RECENTLY_ADDED,
    ITDB_LIMITSORT_MOST_OFTEN_PLAYED,
    ITDB_LIMITSORT_LEAST_OFTEN_PLAYED,
    ITDB_LIMITSORT_MOST_RECENTLY_PLAYED,
    ITDB_LIMITSORT_LEAST_RECENTLY_PLAYED,
    ITDB_LIMITSORT_HIGHEST_RATING,
    ITDB_LIMITSORT_LOWEST_RATING,
};
constexpr quint32 limitTypes[] = {
    ITDB_LIMITTYPE_SONGS,
    ITDB_LIMITTYPE_MINUTES,
    ITDB_LIMITTYPE_HOURS,
    ITDB_LIMITTYPE_MB,
    ITDB_LIMITTYPE_GB,
};
constexpr quint32 units[] = {ITDB_SPLACTION_LAST_DAYS_VALUE, ITDB_SPLACTION_LAST_WEEKS_VALUE,
                             ITDB_SPLACTION_LAST_MONTHS_VALUE};
constexpr quint32 actions[] = {
    ITDB_SPLACTION_IS_INT,
    ITDB_SPLACTION_IS_NOT_INT,
    ITDB_SPLACTION_CONTAINS,
    ITDB_SPLACTION_DOES_NOT_CONTAIN,
    ITDB_SPLACTION_STARTS_WITH,
    ITDB_SPLACTION_ENDS_WITH,
    ITDB_SPLACTION_IS_GREATER_THAN,
    ITDB_SPLACTION_IS_LESS_THAN,
    ITDB_SPLACTION_IS_IN_THE_RANGE,
    ITDB_SPLACTION_IS_IN_THE_LAST,
    ITDB_SPLACTION_IS_NOT_IN_THE_LAST,
};

constexpr qint64 macEpochOffset = 2082844800;
using Field = SmartField;
using Op = SmartOp;

template <typename E, size_t N>
std::optional<E> decode(quint64 code, const quint32 (&table)[N]) {
    const auto* entry = std::find(std::begin(table), std::end(table), code);
    if (entry == std::end(table)) return {};
    return static_cast<E>(entry - table);
}

template <typename E, size_t N>
quint32 encode(E value, const quint32 (&table)[N]) {
    const auto index = static_cast<size_t>(value);
    return index < N ? table[index] : 0;
}

std::optional<SmartRules> decodePreferences(const Itdb_SPLPref& pref, quint32 match) {
    SmartRules result;
    if (pref.matchcheckedonly || (pref.checkrules && match != ITDB_SPLMATCH_AND && match != ITDB_SPLMATCH_OR))
        return {};
    result.matchAll = match != ITDB_SPLMATCH_OR;
    result.liveUpdate = pref.liveupdate;
    result.limit = pref.checklimits;
    const auto type = decode<SmartLimitType>(pref.limittype, limitTypes);
    const auto sort = decode<SmartLimitSort>(pref.limitsort, limitSorts);
    if (result.limit && (!type || !sort || pref.limitvalue > std::numeric_limits<int>::max())) return {};
    if (type) result.limitType = *type;
    if (sort) result.limitSort = *sort;
    if (pref.limitvalue <= std::numeric_limits<int>::max()) result.limitValue = static_cast<int>(pref.limitvalue);
    return result;
}

std::optional<SmartRule> decodeRule(const Itdb_SPLRule& raw, const QString& text, bool macDates) {
    const auto field = decode<Field>(raw.field, fields);
    if (!field) return {};
    std::optional<Op> op;
    if (raw.action == ITDB_SPLACTION_IS_STRING) op = Op::Is;
    else if (raw.action == ITDB_SPLACTION_IS_NOT) op = Op::IsNot;
    else op = decode<Op>(raw.action, actions);
    if (!op || !smartOpsFor(*field).contains(*op)) return {};
    const bool stringAction = (raw.action & 0x01000000) != 0;
    if (isTextField(*field) != stringAction) return {};
    SmartRule rule;
    rule.field = *field;
    rule.op = *op;
    if (stringAction) {
        rule.text = text;
    } else if (*field == Field::Compilation) {
        rule.value = 1;  // The boolean action alone determines the native predicate.
    } else if (*op == Op::InTheLast || *op == Op::NotInTheLast) {
        const auto unit = decode<SmartUnit>(raw.fromunits, units);
        if (!unit || raw.fromdate > 0 || raw.fromdate == std::numeric_limits<qint64>::min()) return {};
        rule.value = -raw.fromdate;
        rule.unit = *unit;
    } else {
        auto value = [&](quint64 input) -> std::optional<qint64> {
            if (*field == Field::Playlist) return static_cast<qint64>(input);
            if (*field == Field::Rating && (input > 100 || input % 20)) return {};
            if (*field == Field::Time && input % 1000) return {};
            if (*field == Field::Rating) return input / 20;
            if (*field == Field::Time) return input / 1000;
            if (isDateField(*field)) {
                const auto seconds = static_cast<qint64>(input);
                if (seconds < -std::numeric_limits<qint64>::max() / 1000 + macEpochOffset
                    || seconds > std::numeric_limits<qint64>::max() / 1000) return {};
                return (seconds - (macDates ? macEpochOffset : 0)) * 1000;
            }
            if (input > quint64(std::numeric_limits<qint64>::max())) return {};
            return input;
        };
        const auto from = value(raw.fromvalue);
        if (!from) return {};
        rule.value = *from;
        if (*op == Op::InRange) {
            const auto to = value(raw.tovalue);
            if (!to) return {};
            rule.to = *to;
        }
    }
    return rule;
}

struct RuleDeleter {
    void operator()(Itdb_SPLRule* rule) const {
        g_free(rule->string);
        g_free(rule);
    }
};
using OwnedRule = std::unique_ptr<Itdb_SPLRule, RuleDeleter>;

OwnedRule encodeRule(const SmartRule& rule) {
    OwnedRule raw(itdb_splr_new());
    raw->field = encode(rule.field, fields);
    if (!raw->field || !smartOpsFor(rule.field).contains(rule.op)) return {};
    raw->action = encode(rule.op, actions);
    if (isTextField(rule.field)) {
        if (rule.op == Op::Is) raw->action = ITDB_SPLACTION_IS_STRING;
        if (rule.op == Op::IsNot) raw->action = ITDB_SPLACTION_IS_NOT;
        if (rule.text.size() > ITDB_SPL_STRING_MAXLEN || rule.text.contains(QChar(u'\0'))) return {};
        raw->string = g_strdup(rule.text.toUtf8().constData());
    } else if (rule.field == Field::Compilation) {
        const bool required = (rule.value != 0) == (rule.op == Op::Is);
        raw->action = required ? ITDB_SPLACTION_IS_INT : ITDB_SPLACTION_IS_NOT_INT;
        raw->fromvalue = 1;
    } else if (rule.op == Op::InTheLast || rule.op == Op::NotInTheLast) {
        raw->fromunits = encode(rule.unit, units);
        if (!raw->fromunits || rule.value < 0) return {};
        raw->fromdate = -rule.value;
    } else {
        auto value = [&](qint64 input) -> std::optional<quint64> {
            if (rule.field == Field::Rating && (input < 0 || input > 5)) return {};
            if (rule.field == Field::Time && (input < 0 || input > std::numeric_limits<qint64>::max() / 1000))
                return {};
            if (rule.field == Field::Rating) return input * 20;
            if (rule.field == Field::Time) return input * 1000;
            if (isDateField(rule.field)) return input / 1000;
            return input;
        };
        const auto from = value(rule.value);
        const auto to = value(rule.op == Op::InRange ? rule.to : rule.value);
        if (!from || !to) return {};
        raw->fromvalue = *from;
        raw->tovalue = *to;
    }
    itdb_splr_validate(raw.get());
    return raw;
}

}  // namespace

std::optional<SmartRules> readSmartPlaylist(const Itdb_Playlist& playlist) {
    auto rules = decodePreferences(playlist.splpref, playlist.splrules.match_operator);
    if (!rules) return {};
    for (const GList* item = playlist.splrules.rules; item; item = item->next) {
        const auto& raw = *static_cast<const Itdb_SPLRule*>(item->data);
        const auto rule = decodeRule(raw, QString::fromUtf8(raw.string), false);
        if (!rule) return {};
        if (playlist.splpref.checkrules) rules->rules.append(*rule);
    }
    return rules;
}

bool writeSmartPlaylist(Itdb_Playlist& playlist, const SmartRules& rules) {
    const auto type = encode(rules.limitType, limitTypes);
    const auto sort = encode(rules.limitSort, limitSorts);
    if (!type || !sort || rules.limitValue < 0) return false;
    std::vector<OwnedRule> encoded;
    for (const auto& rule : rules.rules) {
        auto raw = encodeRule(rule);
        if (!raw) return false;
        encoded.push_back(std::move(raw));
    }
    while (playlist.splrules.rules)
        itdb_splr_remove(&playlist, static_cast<Itdb_SPLRule*>(playlist.splrules.rules->data));
    playlist.is_spl = TRUE;
    playlist.splpref.liveupdate = rules.liveUpdate;
    playlist.splpref.checkrules = !rules.rules.isEmpty();
    playlist.splpref.checklimits = rules.limit;
    playlist.splpref.limittype = type;
    playlist.splpref.limitsort = sort;
    playlist.splpref.limitvalue = rules.limitValue;
    playlist.splpref.matchcheckedonly = FALSE;
    playlist.splrules.match_operator = rules.matchAll ? ITDB_SPLMATCH_AND : ITDB_SPLMATCH_OR;
    for (auto& raw : encoded) itdb_splr_add(&playlist, raw.release(), -1);
    return true;
}

std::optional<SmartRules> parseITunesSmartRules(QByteArrayView info, QByteArrayView criteria, int& unsupportedRule) {
    unsupportedRule = 0;
    if (info.size() < 14) return {};
    // MHOD 50 payload. The reverse-sort flag is separate from the low byte.
    Itdb_SPLPref pref{};
    pref.liveupdate = info[0];
    pref.checkrules = info[1];
    pref.checklimits = info[2];
    pref.limittype = quint8(info[3]);
    pref.limitsort = quint8(info[4]) | (info[13] ? 0x80000000u : 0);
    pref.limitvalue = qFromBigEndian<quint32>(info.data() + 8);
    pref.matchcheckedonly = info[12];

    // MHOD 51 payload. The 136-byte SLst header is followed by rules, each
    // with a 56-byte header and either UTF-16BE text or 68 bytes of operands.
    if (criteria.size() < 136 || !criteria.startsWith("SLst")) return {};
    const auto count = qFromBigEndian<quint32>(criteria.data() + 8);
    auto rules = decodePreferences(pref, qFromBigEndian<quint32>(criteria.data() + 12));
    if (!rules) return {};
    qsizetype offset = 136;
    if (count > quint64(criteria.size() - offset) / 56) return {};
    for (quint32 i = 0; i < count; ++i) {
        unsupportedRule = static_cast<int>(i + 1);
        if (criteria.size() - offset < 56) return {};
        const char* header = criteria.data() + offset;
        Itdb_SPLRule raw{};
        raw.field = qFromBigEndian<quint32>(header);
        raw.action = qFromBigEndian<quint32>(header + 4);
        const auto length = qFromBigEndian<quint32>(header + 52);
        offset += 56;
        if (length > quint64(criteria.size() - offset)) return {};
        const char* data = criteria.data() + offset;
        QString string;
        if (const auto field = decode<Field>(raw.field, fields); field && isTextField(*field)) {
            if (length % 2 || length / 2 > ITDB_SPL_STRING_MAXLEN) return {};
            for (quint32 j = 0; j < length; j += 2) string.append(QChar(qFromBigEndian<quint16>(data + j)));
        } else {
            if (length != 68) return {};
            raw.fromvalue = qFromBigEndian<quint64>(data);
            raw.fromdate = qFromBigEndian<qint64>(data + 8);
            raw.fromunits = qFromBigEndian<quint64>(data + 16);
            raw.tovalue = qFromBigEndian<quint64>(data + 24);
        }
        const auto rule = decodeRule(raw, string, true);
        if (!rule) return {};
        if (pref.checkrules) rules->rules.append(*rule);
        offset += length;
    }
    unsupportedRule = 0;
    return rules;
}

}  // namespace mampod
