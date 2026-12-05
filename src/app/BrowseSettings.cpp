#include "app/BrowseSettings.h"

#include <QCoreApplication>
#include <QSettings>
#include <algorithm>

namespace mampod {
namespace {

constexpr int kMinimumCoverSize = 80;
constexpr int kMaximumCoverSize = 320;

template<typename Enum>
Enum readEnum(const QSettings& settings, const char* key, Enum last) {
    const int value = settings.value(QLatin1StringView(key), 0).toInt();
    return value >= 0 && value <= static_cast<int>(last) ? static_cast<Enum>(value) : Enum{};
}

}  // namespace

QString browseViewName(BrowseView view) {
    switch (view) {
    case BrowseView::RecentlyAdded: return QCoreApplication::translate("BrowseSettings", "Recently Added");
    case BrowseView::Artists: return QCoreApplication::translate("BrowseSettings", "Artists");
    case BrowseView::Albums: return QCoreApplication::translate("BrowseSettings", "Albums");
    case BrowseView::Songs: return QCoreApplication::translate("BrowseSettings", "Songs");
    case BrowseView::Genres: return QCoreApplication::translate("BrowseSettings", "Genres");
    case BrowseView::DeviceSummary: return QCoreApplication::translate("BrowseSettings", "Summary");
    }
    return {};
}

bool BrowseSettings::Options::visible(BrowseView view) const {
    switch (view) {
    case BrowseView::RecentlyAdded: return recentlyAdded;
    case BrowseView::Artists: return artists;
    case BrowseView::Albums: return albums;
    case BrowseView::Genres: return genres;
    case BrowseView::DeviceSummary: return deviceSummary;
    case BrowseView::Songs: return true;
    }
    return false;
}

void BrowseSettings::Options::setVisible(BrowseView view, bool visible) {
    switch (view) {
    case BrowseView::RecentlyAdded: recentlyAdded = visible; break;
    case BrowseView::Artists: artists = visible; break;
    case BrowseView::Albums: albums = visible; break;
    case BrowseView::Genres: genres = visible; break;
    case BrowseView::Songs:
    case BrowseView::DeviceSummary: break;
    }
}

BrowseSettings::BrowseSettings(QObject* parent) : QObject(parent) {
    QSettings settings;
    settings.beginGroup(QStringLiteral("browse"));
    m_options.recentlyAdded = settings.value(QStringLiteral("recentlyAdded"), true).toBool();
    m_options.artists = settings.value(QStringLiteral("artists"), true).toBool();
    m_options.albums = settings.value(QStringLiteral("albums"), true).toBool();
    m_options.genres = settings.value(QStringLiteral("genres"), true).toBool();
    m_options.navigation = readEnum(settings, "navigation", BrowseNavigation::Switcher);
    m_options.albumOpen = readEnum(settings, "albumOpen", AlbumOpenMode::Page);
    m_options.startView = readEnum(settings, "startView", BrowseStartView::LastUsed);
    m_options.coverSize = std::clamp(settings.value(QStringLiteral("coverSize"), 170).toInt(),
                                    kMinimumCoverSize, kMaximumCoverSize);
    m_options.albumSort = readEnum(settings, "albumSort", AlbumSort::RecentlyAdded);
    m_options.tintedPanels = settings.value(QStringLiteral("tintedPanels"), true).toBool();
    m_options.deviceSummary = settings.value(QStringLiteral("deviceSummary"), true).toBool();
}

void BrowseSettings::setOptions(Options options) {
    options.coverSize = std::clamp(options.coverSize, kMinimumCoverSize, kMaximumCoverSize);
    if (options == m_options) return;
    m_options = options;
    QSettings settings;
    settings.beginGroup(QStringLiteral("browse"));
    settings.setValue(QStringLiteral("recentlyAdded"), options.recentlyAdded);
    settings.setValue(QStringLiteral("artists"), options.artists);
    settings.setValue(QStringLiteral("albums"), options.albums);
    settings.setValue(QStringLiteral("genres"), options.genres);
    settings.setValue(QStringLiteral("navigation"), static_cast<int>(options.navigation));
    settings.setValue(QStringLiteral("albumOpen"), static_cast<int>(options.albumOpen));
    settings.setValue(QStringLiteral("startView"), static_cast<int>(options.startView));
    settings.setValue(QStringLiteral("coverSize"), options.coverSize);
    settings.setValue(QStringLiteral("albumSort"), static_cast<int>(options.albumSort));
    settings.setValue(QStringLiteral("tintedPanels"), options.tintedPanels);
    settings.setValue(QStringLiteral("deviceSummary"), options.deviceSummary);
    Q_EMIT changed();
}

BrowseView BrowseSettings::initialView() const {
    auto view = BrowseView::Albums;
    if (m_options.startView == BrowseStartView::Songs) view = BrowseView::Songs;
    if (m_options.startView == BrowseStartView::LastUsed) {
        QSettings settings;
        settings.beginGroup(QStringLiteral("browse"));
        if (settings.contains(QStringLiteral("lastView")))
            view = readEnum(settings, "lastView", BrowseView::RecentlyAdded);
    }
    return m_options.visible(view) ? view : BrowseView::Songs;
}

void BrowseSettings::rememberView(BrowseView view) const {
    if (view != BrowseView::DeviceSummary)
        QSettings().setValue(QStringLiteral("browse/lastView"), static_cast<int>(view));
}

}  // namespace mampod
