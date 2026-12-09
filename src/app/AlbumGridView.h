#pragma once

#include "app/CoverCache.h"
#include "library/AlbumGroups.h"

#include <QCollator>
#include <QPointer>
#include <QWidget>

class QStackedLayout;

namespace mampod {

class AlbumDetailWidget;

class AlbumGridView : public QWidget {
    Q_OBJECT
public:
    enum class Sort { Artist, Title, Year, RecentlyAdded };
    enum class OpenMode { BelowRow, Page };

    explicit AlbumGridView(CoverCache* cache, QWidget* parent = nullptr);

    void setAlbums(QList<AlbumGroup> albums, const IpodSnapshot& snapshot, bool library);
    void setFilterText(QString text);
    void setCoverSize(int px);
    void setSort(Sort sort);
    void setOnDeviceTrackIds(QSet<quint64> ids);
    void setOpenMode(OpenMode mode);
    void setCanAddToDevice(bool enabled);
    QList<quint64> selectedTrackIds() const;
    bool revealTrackAlbum(quint64 trackId);

Q_SIGNALS:
    void playRequested(QList<quint64> ids, int startIndex, bool shuffle);
    void addToDeviceRequested(QList<quint64> ids);
    void contextMenuRequested(QList<quint64> ids, QPoint globalPos);
    void findArtworkRequested(QList<quint64> ids);
    void selectionChanged();

private:
    class Grid;
    struct Entry {
        AlbumGroup album;
        CoverRequest cover;
        QDateTime added;
    };

    void rebuild();
    void select(int index);
    void toggle(int index);
    void openAlbum(int index);
    void closeAlbum();
    void updateOpenMode();
    void play(int index);
    const Entry& entry(int index) const { return m_entries.at(m_visible.at(index)); }

    QPointer<CoverCache> m_cache;
    SnapshotPtr m_snapshot;
    QList<Entry> m_entries;
    QList<int> m_visible;
    QString m_filter;
    QCollator m_collator;
    Sort m_sort = Sort::Artist;
    OpenMode m_openMode = OpenMode::BelowRow;
    int m_coverSize = 160;
    int m_selected = -1;
    int m_open = -1;
    bool m_library = false;
    bool m_canAdd = false;
    QSet<quint64> m_deviceIds;
    Grid* m_grid;
    QWidget* m_page;
    QStackedLayout* m_stack;
    AlbumDetailWidget* m_detail;
};

}  // namespace mampod
