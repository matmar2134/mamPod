#pragma once

#include <QObject>

namespace mampod {

enum class BrowseView { Songs, Albums, Artists, Genres, RecentlyAdded, DeviceSummary };
enum class BrowseNavigation { Sidebar, Switcher };
enum class AlbumOpenMode { BelowRow, Page };
enum class BrowseStartView { Albums, Songs, LastUsed };
enum class AlbumSort { Artist, Title, Year, RecentlyAdded };

inline constexpr BrowseView libraryBrowseViews[] = {
    BrowseView::RecentlyAdded, BrowseView::Artists, BrowseView::Albums, BrowseView::Songs, BrowseView::Genres
};

QString browseViewName(BrowseView view);

class BrowseSettings : public QObject {
    Q_OBJECT
public:
    struct Options {
        bool recentlyAdded = true;
        bool artists = true;
        bool albums = true;
        bool genres = true;
        BrowseNavigation navigation = BrowseNavigation::Sidebar;
        AlbumOpenMode albumOpen = AlbumOpenMode::BelowRow;
        BrowseStartView startView = BrowseStartView::Albums;
        int coverSize = 170;
        AlbumSort albumSort = AlbumSort::Artist;
        bool tintedPanels = true;
        bool deviceSummary = true;

        bool visible(BrowseView view) const;
        void setVisible(BrowseView view, bool visible);
        bool operator==(const Options&) const = default;
    };

    explicit BrowseSettings(QObject* parent = nullptr);
    const Options& options() const { return m_options; }
    void setOptions(Options options);
    BrowseView initialView() const;
    void rememberView(BrowseView view) const;

Q_SIGNALS:
    void changed();

private:
    Options m_options;
};

}  // namespace mampod
