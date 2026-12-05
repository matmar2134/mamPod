#pragma once

#include <QDateTime>
#include <QNetworkAccessManager>
#include <QUrl>

#include <functional>

class QSettings;

namespace mampod {

class UpdateChecker : public QObject {
    Q_OBJECT
public:
    struct Release {
        QString version;
        QUrl url;
        QString body;
    };

    enum class Status { UpToDate, Available, Error };
    struct Result {
        Status status;
        Release release;
        QString reason;
    };

    explicit UpdateChecker(QObject* parent = nullptr);
    void setServiceUrl(const QUrl& url) { m_serviceUrl = url; }
    void check(QSettings& settings, std::function<void(Result)> finished);

    static int compareVersions(const QString& left, const QString& right);
    static Result parseRelease(const QByteArray& json, const QString& currentVersion);
    static bool automaticCheckDue(const QSettings& settings, bool enabled, const QDateTime& now);
    static bool isSkipped(const QSettings& settings, const QString& version);
    static void skipVersion(QSettings& settings, const QString& version);

private:
    QNetworkAccessManager m_network;
    QUrl m_serviceUrl;
};

}  // namespace mampod
