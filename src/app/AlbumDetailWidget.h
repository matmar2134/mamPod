#pragma once

#include "app/CoverCache.h"
#include "library/AlbumGroups.h"

#include <QPointer>
#include <QWidget>

class QBoxLayout;
class QVBoxLayout;
class QGridLayout;
class QLabel;
class QPushButton;

namespace mampod {

class AlbumDetailWidget : public QWidget {
    Q_OBJECT
public:
    explicit AlbumDetailWidget(CoverCache* cache, QWidget* parent = nullptr, bool compactTracks = false);

    void setAlbum(const AlbumGroup& album, const IpodSnapshot& snapshot, bool library);
    void setCanAddToDevice(bool enabled);
    void setOnDeviceTrackIds(QSet<quint64> ids);
    void setCoverSize(int size);
    QList<quint64> selectedTrackIds() const;
    QColor panelColor() const;
    int heightForWidth(int width) const override;
    bool hasHeightForWidth() const override { return true; }

Q_SIGNALS:
    void playRequested(QList<quint64> ids, int startIndex, bool shuffle);
    void addToDeviceRequested(QList<quint64> ids);
    void contextMenuRequested(QList<quint64> ids, QPoint globalPos);
    void findArtworkRequested(QList<quint64> ids);
    void selectionChanged();

protected:
    void resizeEvent(QResizeEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    class TrackList;
    void updateCover();
    void updateColors();
    void updateTrackLayout(int width);

    const bool m_compactTracks;
    QPointer<CoverCache> m_cache;
    CoverRequest m_request;
    QList<quint64> m_ids;
    QString m_mountPoint;
    int m_coverSize = 150;
    bool m_twoLineTracks = false;  // compilations show each song's artist
    bool m_library = false;
    bool m_canAdd = false;
    QSet<quint64> m_onDeviceIds;
    QLabel* m_cover;
    QLabel* m_title;
    QLabel* m_artist;
    int trackRowHeight() const;
    class MetaLabel;
    MetaLabel* m_meta;
    QLabel* m_badge;
    QPushButton* m_findArtwork;
    QPushButton* m_add;
    TrackList* m_tracks;
    QBoxLayout* m_header;
    QVBoxLayout* m_info = nullptr;
    QGridLayout* m_buttons;
    bool m_buttonsWrapped = false;
};

}  // namespace mampod
