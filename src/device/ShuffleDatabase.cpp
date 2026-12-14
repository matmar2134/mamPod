#include "device/ShuffleDatabase.h"

#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>

namespace mampod::ShuffleDatabase {
namespace {

// iTunesSD header ("bdhs"): byte 29 is 1 when VoiceOver is on.
constexpr qint64 kVoiceOverOffset = 29;
constexpr char kManifest[] = "mamPod.json";

QString itunesSdPath(const QString& mountPoint) {
    return QDir(mountPoint).filePath(QStringLiteral("iPod_Control/iTunes/iTunesSD"));
}

QString speakableDir(const QString& mountPoint) {
    return QDir(mountPoint).filePath(QStringLiteral("iPod_Control/Speakable"));
}

bool isSpeakableFile(const QString& name) {
    static const QRegularExpression pattern(QStringLiteral("^[0-9A-F]{16}\\.WAV$"),
                                            QRegularExpression::CaseInsensitiveOption);
    return pattern.match(name).hasMatch();
}

}  // namespace

std::optional<bool> voiceOver(const QString& mountPoint) {
    QFile file(itunesSdPath(mountPoint));
    if (!file.open(QIODevice::ReadOnly)) return {};
    const QByteArray header = file.read(64);
    if (header.size() < 64 || !header.startsWith("bdhs")) return {};
    return header.at(kVoiceOverOffset) != 0;
}

bool setVoiceOver(const QString& mountPoint, bool enabled, QString* error) {
    if (!voiceOver(mountPoint)) {
        if (error) *error = QStringLiteral("The iPod has no iTunesSD database to change.");
        return false;
    }
    QFile file(itunesSdPath(mountPoint));
    const char value = enabled ? 1 : 0;
    if (!file.open(QIODevice::ReadWrite) || !file.seek(kVoiceOverOffset) || file.write(&value, 1) != 1 ||
        !file.flush()) {
        if (error) *error = file.errorString();
        return false;
    }
    return true;
}

QString trackAnnouncement(const QString& title, const QString& artist, const QString& fallback) {
    const QString name = title.trimmed().isEmpty() ? fallback : title.trimmed();
    if (artist.trimmed().isEmpty()) return name;
    return QStringLiteral("%1 by %2").arg(name, artist.trimmed());
}

QString speakableFileName(quint64 id) {
    return QStringLiteral("%1").arg(id, 16, 16, QLatin1Char('0')).toUpper() + QStringLiteral(".wav");
}

SpeakableResult updateSpeakable(const QString& mountPoint, const QList<Spoken>& tracks,
                                const QList<Spoken>& playlists, const Synthesize& synthesize,
                                const std::function<void(int, int)>& progress, const std::atomic<bool>* cancel) {
    SpeakableResult result;
    const QDir root(speakableDir(mountPoint));
    QJsonObject manifest;
    {
        QFile file(root.filePath(QString::fromLatin1(kManifest)));
        if (file.open(QIODevice::ReadOnly)) manifest = QJsonDocument::fromJson(file.readAll()).object();
    }

    struct Wanted {
        QString relative;
        QString text;
    };
    QList<Wanted> missing;
    QJsonObject kept;
    for (const auto& [folder, items] :
         {std::pair{QStringLiteral("Tracks"), &tracks}, std::pair{QStringLiteral("Playlists"), &playlists}}) {
        QDir dir(root.filePath(folder));
        if (!dir.exists() && !QDir().mkpath(dir.path())) {
            result.errors << QStringLiteral("Could not create %1").arg(QDir::toNativeSeparators(dir.path()));
            continue;
        }
        // FAT is case-insensitive: names are compared in upper case.
        struct Item {
            QString name;
            QString text;
        };
        QHash<QString, Item> wanted;  // upper-case file name -> what it should say
        for (const Spoken& item : *items) {
            const QString name = speakableFileName(item.id);
            wanted.insert(name.toUpper(), {name, item.text});
        }

        QHash<QString, QString> present;  // upper-case file name -> actual name
        for (const QString& name : dir.entryList({QStringLiteral("*.wav")}, QDir::Files))
            if (isSpeakableFile(name)) present.insert(name.toUpper(), name);

        for (auto it = present.cbegin(); it != present.cend(); ++it) {
            if (wanted.contains(it.key())) continue;
            if (dir.remove(it.value())) {
                ++result.removed;
            } else {
                result.errors << QStringLiteral("Could not remove %1").arg(QDir::toNativeSeparators(dir.filePath(it.value())));
            }
        }
        for (auto it = wanted.cbegin(); it != wanted.cend(); ++it) {
            const QString relative = folder + u'/' + it->name;
            const QJsonValue said = manifest.value(relative);
            const bool exists = present.contains(it.key());
            // Unlisted files (made by iTunes) are assumed to be right.
            if (exists && (said.isUndefined() || said.toString() == it->text)) {
                kept.insert(relative, said.isUndefined() ? QJsonValue(it->text) : said);
                continue;
            }
            missing.append({relative, it->text});
        }
    }

    const int total = static_cast<int>(missing.size());
    for (int i = 0; i < total; ++i) {
        if (cancel && *cancel) {
            result.cancelled = true;
            // Remember what the files not yet redone still say.
            for (int j = i; j < total; ++j) {
                const QJsonValue said = manifest.value(missing[j].relative);
                if (!said.isUndefined() && QFile::exists(root.filePath(missing[j].relative)))
                    kept.insert(missing[j].relative, said);
            }
            break;
        }
        if (progress) progress(i, total);
        const Wanted& w = missing[i];
        QString error;
        if (synthesize(w.text, root.filePath(w.relative), &error)) {
            kept.insert(w.relative, w.text);
            ++result.created;
        } else {
            result.errors << QStringLiteral("%1: %2").arg(w.text, error);
            QFile::remove(root.filePath(w.relative));
        }
    }
    if (progress && total) progress(total, total);

    QSaveFile file(root.filePath(QString::fromLatin1(kManifest)));
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(kept).toJson(QJsonDocument::Compact)) < 0 ||
        !file.commit()) {
        result.errors << QStringLiteral("Could not save %1").arg(QString::fromLatin1(kManifest));
    }
    return result;
}

}  // namespace mampod::ShuffleDatabase
