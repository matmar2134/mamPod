#pragma once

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
        ColumnCount
    };

    // Raw value used for sorting (numbers sort numerically, not as text).
    static constexpr int SortRole = Qt::UserRole + 1;
    // Concatenated searchable text for the filter box.
    static constexpr int SearchRole = Qt::UserRole + 2;

    explicit TrackTableModel(QObject* parent = nullptr);

    void setSnapshot(std::shared_ptr<const IpodSnapshot> snapshot);
    void showPlaylist(int playlistIndex);  // -1 = all tracks
    void clear();

    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;

    static QString formatLength(qint64 ms);
    static QString formatSize(qint64 bytes);

private:
    std::shared_ptr<const IpodSnapshot> m_snapshot;
    QVector<int> m_rows;
};

}  // namespace mampod
