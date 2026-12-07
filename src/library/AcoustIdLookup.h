#pragma once

#include "device/ChangeSet.h"
#include "library/Track.h"
#include "media/AudioFingerprint.h"

#include <functional>

namespace mampod {

class LibraryDatabase;

struct SoundSuggestion {
    QString title;
    QString artist;
    QString album;
    int trackNumber = 0;
    int year = 0;
    QString error;
    qint64 size = 0;
    qint64 modifiedMs = 0;

    TrackEdit editFor(const Track& track) const;
};

// Runs on the library worker, with a pool of local decoders and one AcoustID
// request at a time. The database must belong to the calling thread.
class AcoustIdLookup {
public:
    enum class Outcome { Finished, UserKeyNeeded };
    using Found = std::function<void(int index, const SoundSuggestion&)>;
    using FingerprintReader = std::function<AudioFingerprint(const QString&, qint64, const std::atomic<bool>&)>;

    explicit AcoustIdLookup(const QString& clientKey, const QString& userKey = {},
                            FingerprintReader fingerprint = fingerprintAudio);
    static QString configuredClientKey();
    void setServiceUrls(const QString& acoustId, const QString& musicBrainz);
    Outcome lookUp(LibraryDatabase& db, const QList<Track>& tracks, const std::atomic<bool>& cancel,
                   const Found& found, int processingThreads = 0) const;

private:
    QString m_clientKey;
    QString m_userKey;
    QString m_acoustId = QStringLiteral("https://api.acoustid.org");
    QString m_musicBrainz = QStringLiteral("https://musicbrainz.org");
    FingerprintReader m_fingerprint;
};

} // namespace mampod

Q_DECLARE_METATYPE(mampod::SoundSuggestion)
