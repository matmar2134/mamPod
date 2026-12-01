#include "library/TrackTableModel.h"

#include <QDataStream>
#include <QIODevice>
#include <QLocale>
#include <QMimeData>
#include <QSet>

#include <numeric>

namespace mampod {

TrackTableModel::TrackTableModel(QObject* parent) : QAbstractTableModel(parent) {}

void TrackTableModel::setSnapshot(std::shared_ptr<const IpodSnapshot> snapshot) {
    beginResetModel();
    m_snapshot = std::move(snapshot);
    m_rows.clear();
    endResetModel();
}

void TrackTableModel::showPlaylist(int playlistIndex) {
    beginResetModel();
    m_rows.clear();
    if (m_snapshot) {
        if (playlistIndex >= 0 && playlistIndex < m_snapshot->playlists.size()) {
            m_rows = m_snapshot->playlists[playlistIndex].trackIndexes;
        } else {
            m_rows.resize(m_snapshot->tracks.size());
            std::iota(m_rows.begin(), m_rows.end(), 0);
        }
    }
    endResetModel();
}

void TrackTableModel::clear() {
    setSnapshot(nullptr);
}

const Track* TrackTableModel::trackAt(int row) const {
    if (!m_snapshot || row < 0 || row >= m_rows.size()) return nullptr;
    return &m_snapshot->tracks[m_rows[row]];
}

Qt::ItemFlags TrackTableModel::flags(const QModelIndex& index) const {
    Qt::ItemFlags f = QAbstractTableModel::flags(index);
    if (index.isValid()) f |= Qt::ItemIsDragEnabled;
    return f;
}

QStringList TrackTableModel::mimeTypes() const {
    return {QString::fromLatin1(kTrackIdsMime)};
}

QMimeData* TrackTableModel::mimeData(const QModelIndexList& indexes) const {
    QList<quint64> ids;
    QSet<int> rows;
    for (const QModelIndex& index : indexes) {
        if (rows.contains(index.row())) continue;
        rows.insert(index.row());
        if (const Track* t = trackAt(index.row())) ids.append(t->id);
    }
    QByteArray data;
    QDataStream stream(&data, QIODevice::WriteOnly);
    stream << ids;
    auto* mime = new QMimeData;
    mime->setData(QString::fromLatin1(kTrackIdsMime), data);
    return mime;
}

QList<quint64> TrackTableModel::decodeTrackIds(const QMimeData* mime) {
    QList<quint64> ids;
    if (!mime || !mime->hasFormat(QString::fromLatin1(kTrackIdsMime))) return ids;
    QDataStream stream(mime->data(QString::fromLatin1(kTrackIdsMime)));
    stream >> ids;
    return ids;
}

int TrackTableModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_rows.size());
}

int TrackTableModel::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : ColumnCount;
}

QString TrackTableModel::formatLength(qint64 ms) {
    if (ms <= 0) return {};
    const qint64 total = ms / 1000;
    const qint64 h = total / 3600;
    const qint64 m = (total / 60) % 60;
    const qint64 s = total % 60;
    return h > 0 ? QStringLiteral("%1:%2:%3").arg(h).arg(m, 2, 10, QLatin1Char('0')).arg(s, 2, 10, QLatin1Char('0'))
                 : QStringLiteral("%1:%2").arg(m).arg(s, 2, 10, QLatin1Char('0'));
}

QString TrackTableModel::formatSize(qint64 bytes) {
    return bytes > 0 ? QLocale().formattedDataSize(bytes, 1) : QString();
}

QVariant TrackTableModel::data(const QModelIndex& index, int role) const {
    if (!m_snapshot || !index.isValid() || index.row() >= m_rows.size()) return {};
    const Track& t = m_snapshot->tracks[m_rows[index.row()]];

    if (role == TrackIdRole) return QVariant::fromValue(t.id);

    if (role == SearchRole) {
        return QString(t.title + u'\n' + t.artist + u'\n' + t.album + u'\n' + t.albumArtist + u'\n' + t.genre +
                       u'\n' + t.composer);
    }

    if (role == SortRole) {
        switch (index.column()) {
            case TrackNumber: return t.trackNumber;
            case Length: return t.lengthMs;
            case Year: return t.year;
            case Plays: return t.playCount;
            case Rating: return t.rating;
            case Size: return t.sizeBytes;
            // Sorting by artist or album keeps albums together and in track order.
            case Artist: {
                const QString& artist = t.albumArtist.isEmpty() ? t.artist : t.albumArtist;
                return QString(artist.toCaseFolded() + u'\x1f' + t.album.toCaseFolded() + u'\x1f' +
                               QString::number(t.trackNumber).rightJustified(4, u'0'));
            }
            case Album:
                return QString(t.album.toCaseFolded() + u'\x1f' +
                               QString::number(t.trackNumber).rightJustified(4, u'0'));
            default: return data(index, Qt::DisplayRole).toString().toCaseFolded();
        }
    }

    if (role == Qt::TextAlignmentRole) {
        switch (index.column()) {
            case TrackNumber:
            case Length:
            case Year:
            case Plays:
            case Size: return QVariant(Qt::AlignRight | Qt::AlignVCenter);
            default: return {};
        }
    }

    if (role == Qt::ToolTipRole && index.column() == Title) {
        return t.ipodPath;
    }

    if (role != Qt::DisplayRole) return {};

    switch (index.column()) {
        case TrackNumber: return t.trackNumber > 0 ? QString::number(t.trackNumber) : QString();
        case Title: return t.title;
        case Artist: return t.artist;
        case Album: return t.album;
        case Genre: return t.genre;
        case Length: return formatLength(t.lengthMs);
        case Year: return t.year > 0 ? QString::number(t.year) : QString();
        case Kind: return t.fileType;
        case Plays: return t.playCount > 0 ? QString::number(t.playCount) : QString();
        case Rating: return QString(t.rating, QChar(0x2605));  // ★
        case Size: return formatSize(t.sizeBytes);
        default: return {};
    }
}

QVariant TrackTableModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) return {};
    switch (section) {
        case TrackNumber: return tr("#");
        case Title: return tr("Title");
        case Artist: return tr("Artist");
        case Album: return tr("Album");
        case Genre: return tr("Genre");
        case Length: return tr("Time");
        case Year: return tr("Year");
        case Kind: return tr("Kind");
        case Plays: return tr("Plays");
        case Rating: return tr("Rating");
        case Size: return tr("Size");
        default: return {};
    }
}

}  // namespace mampod
