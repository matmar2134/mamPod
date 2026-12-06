#pragma once

#include <QByteArray>
#include <QString>
#include <QUrl>

#include <atomic>

class QNetworkAccessManager;
class QNetworkDiskCache;
class QJsonObject;

namespace mampod::musicbrainz {

struct Response {
    int status = 0;
    QByteArray body;
    QString error;
    bool timedOut = false;
};

QString lucenePhrase(const QString& value);
QString titleKey(const QString& title);
QString artistCredit(const QJsonObject& entity);
QUrl serviceUrl(QString base, const QString& path);
QNetworkDiskCache& installCache(QNetworkAccessManager& manager);

// Shared transport for MusicBrainz JSON and Cover Art Archive images.
Response get(QNetworkAccessManager& manager, const QUrl& url, bool musicBrainz,
             const std::atomic<bool>& cancel);
// Cached, globally paced MusicBrainz JSON requests, including release details.
Response search(QNetworkAccessManager& manager, QNetworkDiskCache& cache, const QUrl& url,
                const std::atomic<bool>& cancel);

} // namespace mampod::musicbrainz
