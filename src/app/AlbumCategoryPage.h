#pragma once

#include "app/AlbumGridView.h"
#include "app/BrowseSettings.h"

class QLabel;
class QListWidget;
class QListWidgetItem;
class QScrollArea;
class QVBoxLayout;

namespace mampod {

class AlbumCategoryPage : public QWidget {
    Q_OBJECT
public:
    AlbumCategoryPage(CoverCache* cache, BrowseView view, QWidget* parent);
    void setAlbums(const QList<AlbumGroup>& albums, const SnapshotPtr& snapshot);
    void setFilterText(const QString& text);
    void setDeviceState(bool canAdd, const QSet<quint64>& ids);
    QList<quint64> selectedTrackIds() const;
    static QString artistName(const Track& track);
    bool revealArtist(const QString& artist);

Q_SIGNALS:
    void playRequested(QList<quint64> ids, int startIndex, bool shuffle);
    void addToDeviceRequested(QList<quint64> ids);
    void contextMenuRequested(QList<quint64> ids, QPoint globalPos);
    void findArtworkRequested(QList<quint64> ids);
    void selectionChanged();

private:
    void filter();
    void selectCategory(QListWidgetItem* item);
    void appendAlbums();

    struct Category {
        QString name;
        QList<int> albums;
        qsizetype songs = 0;
    };
    CoverCache* m_cache;
    BrowseView m_view;
    SnapshotPtr m_snapshot;
    QList<AlbumGroup> m_albums;
    QHash<QString, Category> m_categories;
    QString m_filter;
    QString m_selectedCategory;
    QString m_displayedCategory;
    QList<int> m_pending;
    qsizetype m_next = 0;
    QListWidget* m_list;
    QScrollArea* m_scroll;
    QLabel* m_heading;
    QLabel* m_counts;
    QVBoxLayout* m_layout;
    QPointer<AlbumDetailWidget> m_selected;
    QList<AlbumDetailWidget*> m_details;
    QSet<quint64> m_onDevice;
    bool m_appending = false;
    bool m_canAdd = false;
};

}  // namespace mampod
