#pragma once

#include "device/ChangeSet.h"
#include "library/Track.h"

#include <QAbstractTableModel>

#include <memory>

namespace mampod {

// Table of tracks backed by an immutable snapshot. Switching playlists only
// swaps the row index list, so even very large libraries switch instantly.
class TrackTableModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Column {
        TrackNumber,
        Title,
        Artist,
        Album,
        Genre,
        Length,
        Year,
        Kind,
        Plays,
        Rating,
        Size,
        AlbumArtist,
        Composer,
        DiscNumber,
        TrackCount,
        DiscCount,
        Comment,
        ColumnCount
    };

    // Raw value used for sorting (numbers sort numerically, not as text).
    static constexpr int SortRole = Qt::UserRole + 1;
    // Concatenated searchable text for the filter box.
    static constexpr int SearchRole = Qt::UserRole + 2;
    // The track's id (quint64).
    static constexpr int TrackIdRole = Qt::UserRole + 3;

    // MIME type used when dragging songs onto a playlist.
    static constexpr auto kTrackIdsMime = "application/x-mampod-track-ids";

    explicit TrackTableModel(QObject* parent = nullptr);

    void setSnapshot(std::shared_ptr<const IpodSnapshot> snapshot);
    void showPlaylist(int playlistIndex);  // -1 = all tracks
    void setEditingEnabled(bool enabled) { m_editingEnabled = enabled; }
    void clear();
    const Track* trackAt(int row) const;

    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    bool setData(const QModelIndex& index, const QVariant& value, int role) override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;
    QStringList mimeTypes() const override;
    QMimeData* mimeData(const QModelIndexList& indexes) const override;

    static QMimeData* trackIdsMime(const QString& mountPoint, const QList<quint64>& ids);
    static QString dragMountPoint(const QMimeData* mime);
    static QList<quint64> decodeTrackIds(const QMimeData* mime);

    static QString formatLength(qint64 ms);
    static QString formatSize(qint64 bytes);
    static int numericEditMaximum(int column);

Q_SIGNALS:
    void trackEdited(const TrackEdit& edit);

private:
    std::shared_ptr<const IpodSnapshot> m_snapshot;
    QVector<int> m_rows;
    bool m_editingEnabled = true;
};

}  // namespace mampod
