#pragma once

#include <QList>
#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>
#include <optional>

namespace mampod {

// The iPod shuffle has no screen. It plays from iTunesSD, a simpler database
// that libgpod writes next to the iTunesDB. The 3rd and 4th gen shuffles also
// speak song and playlist names (VoiceOver) from WAV files in
// iPod_Control/Speakable, named after each song's or playlist's ID.
namespace ShuffleDatabase {

// Whether VoiceOver is on in iTunesSD's header. Empty when there is no
// iTunesSD in the 3rd/4th gen format.
std::optional<bool> voiceOver(const QString& mountPoint);
bool setVoiceOver(const QString& mountPoint, bool enabled, QString* error);

struct Spoken {
    quint64 id = 0;
    QString text;
};

// What a song is announced as: "Title by Artist".
QString trackAnnouncement(const QString& title, const QString& artist, const QString& fallback);

// The file VoiceOver plays for an ID: its 16 hex digits, most significant
// first, plus ".wav".
QString speakableFileName(quint64 id);

using Synthesize = std::function<bool(const QString& text, const QString& wavPath, QString* error)>;

struct SpeakableResult {
    int created = 0;
    int removed = 0;
    QStringList errors;
    bool cancelled = false;
};

// Makes Speakable/Tracks and Speakable/Playlists hold exactly one WAV per
// item: speaks missing (or renamed) ones and removes those of songs and
// playlists that are gone. What each file says is kept in
// Speakable/mamPod.json; a file from iTunes that isn't listed there is kept
// as it is.
SpeakableResult updateSpeakable(const QString& mountPoint, const QList<Spoken>& tracks,
                                const QList<Spoken>& playlists, const Synthesize& synthesize,
                                const std::function<void(int done, int total)>& progress = {},
                                const std::atomic<bool>* cancel = nullptr);

}  // namespace ShuffleDatabase
}  // namespace mampod
