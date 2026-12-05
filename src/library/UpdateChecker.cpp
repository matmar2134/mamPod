#include "library/UpdateChecker.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSettings>
#include <QVersionNumber>

namespace mampod {
namespace {

constexpr auto lastCheckKey = "updates/lastCheck";
constexpr auto skippedVersionKey = "updates/skippedVersion";
constexpr qint64 checkIntervalSeconds = 24 * 60 * 60;

QString versionFromTag(const QString& tag) {
    return tag.startsWith(u'v') ? tag.mid(1) : tag;
}

const QRegularExpression& versionPattern() {
    static const QRegularExpression pattern(QStringLiteral(R"(\A([0-9]+(?:\.[0-9]+)*)(?:-[a-zA-Z0-9]+(?:[.-][a-zA-Z0-9]+)*)?\z)"));
    return pattern;
}

}  // namespace

UpdateChecker::UpdateChecker(QObject* parent)
    : QObject(parent),
      m_serviceUrl(QStringLiteral("https://api.github.com/repos/matmar2134/mamPod/releases/latest")) {}

int UpdateChecker::compareVersions(const QString& left, const QString& right) {
    qsizetype leftSuffixStart = 0;
    qsizetype rightSuffixStart = 0;
    const auto leftVersion = QVersionNumber::fromString(left, &leftSuffixStart).normalized();
    const auto rightVersion = QVersionNumber::fromString(right, &rightSuffixStart).normalized();
    const int comparison = QVersionNumber::compare(leftVersion, rightVersion);
    if (comparison != 0) return comparison;

    const auto leftSuffix = QStringView(left).mid(leftSuffixStart);
    const auto rightSuffix = QStringView(right).mid(rightSuffixStart);
    if (leftSuffix.isEmpty() != rightSuffix.isEmpty()) return leftSuffix.isEmpty() ? 1 : -1;
    return leftSuffix.compare(rightSuffix, Qt::CaseInsensitive);
}

UpdateChecker::Result UpdateChecker::parseRelease(const QByteArray& json, const QString& currentVersion) {
    const auto document = QJsonDocument::fromJson(json);
    const auto release = document.object();
    const QString tag = release.value(QStringLiteral("tag_name")).toString();
    if (release.value(QStringLiteral("draft")).toBool() ||
        release.value(QStringLiteral("prerelease")).toBool() || tag == QStringLiteral("staging")) {
        return {Status::UpToDate, {}, {}};
    }

    const QString version = versionFromTag(tag);
    const auto versionMatch = versionPattern().match(version);
    qsizetype suffixStart = 0;
    const auto parsedVersion = QVersionNumber::fromString(version, &suffixStart);
    const QUrl url(release.value(QStringLiteral("html_url")).toString(), QUrl::StrictMode);
    if (!versionMatch.hasMatch() || parsedVersion.isNull() || suffixStart != versionMatch.capturedLength(1) ||
        !url.isValid() || url.scheme() != QStringLiteral("https") || url.host().isEmpty() ||
        !url.userInfo().isEmpty()) {
        return {Status::Error, {}, tr("GitHub returned release information mamPod couldn't read.")};
    }

    if (compareVersions(version, currentVersion) <= 0) return {Status::UpToDate, {}, {}};
    return {Status::Available, {version, url, release.value(QStringLiteral("body")).toString()}, {}};
}

bool UpdateChecker::automaticCheckDue(const QSettings& settings, bool enabled, const QDateTime& now) {
    const auto last = settings.value(QLatin1String(lastCheckKey)).toDateTime();
    return enabled && (!last.isValid() || last.secsTo(now) >= checkIntervalSeconds);
}

bool UpdateChecker::isSkipped(const QSettings& settings, const QString& version) {
    return settings.value(QLatin1String(skippedVersionKey)).toString() == version;
}

void UpdateChecker::skipVersion(QSettings& settings, const QString& version) {
    settings.setValue(QLatin1String(skippedVersionKey), version);
}

void UpdateChecker::check(QSettings& settings, std::function<void(Result)> finished) {
    settings.setValue(QLatin1String(lastCheckKey), QDateTime::currentDateTimeUtc());

    QNetworkRequest request(m_serviceUrl);
    request.setRawHeader("User-Agent", "mamPod/" MAMPOD_VERSION " ( https://github.com/matmar2134/mamPod )");
    request.setRawHeader("Accept", "application/vnd.github+json");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setTransferTimeout(10000);
    auto* reply = m_network.get(request);
    connect(reply, &QNetworkReply::finished, this, [reply, finished = std::move(finished)] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 429 || (status == 403 && (reply->rawHeader("X-RateLimit-Remaining") == "0" ||
                                               reply->hasRawHeader("Retry-After")))) {
            finished({Status::Error, {}, tr("GitHub's update check limit was reached. Try again later.")});
        } else if (status == 403) {
            finished({Status::Error, {}, tr("GitHub refused the request. Try again later.")});
        } else if (status != 0 && status != 200) {
            finished({Status::Error, {}, tr("GitHub couldn't provide the latest release. Try again later.")});
        } else if (reply->error() != QNetworkReply::NoError) {
            finished({Status::Error, {}, tr("mamPod couldn't connect to GitHub. Check your internet connection and try again.")});
        } else {
            finished(parseRelease(reply->readAll(), QStringLiteral(MAMPOD_VERSION)));
        }
    });
}

}  // namespace mampod
