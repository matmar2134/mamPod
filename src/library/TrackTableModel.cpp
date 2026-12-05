#include "library/TrackTableModel.h"

#include <QApplication>
#include <QPalette>
#include <QDataStream>
#include <QIODevice>
#include <QLocale>
#include <QMimeData>
#include <QSet>

#include <numeric>
#include <optional>

namespace mampod {
namespace {

std::optional<TrackField> editableField(int column) {
    switch (column) {
        case TrackTableModel::TrackNumber: return TrackField::TrackNumber;
        case TrackTableModel::TrackCount: return TrackField::TrackCount;
        case TrackTableModel::DiscNumber: return TrackField::DiscNumber;
        case TrackTableModel::DiscCount: return TrackField::DiscCount;
        case TrackTableModel::Title: return TrackField::Title;
        case TrackTableModel::Artist: return TrackField::Artist;
        case TrackTableModel::Album: return TrackField::Album;
        case TrackTableModel::AlbumArtist: return TrackField::AlbumArtist;
        case TrackTableModel::Genre: return TrackField::Genre;
        case TrackTableModel::Composer: return TrackField::Composer;
        case TrackTableModel::Comment: return TrackField::Comment;
        case TrackTableModel::Year: return TrackField::Year;
        case TrackTableModel::Rating: return TrackField::Rating;
        default: return std::nullopt;
    }
}

QString positiveNumber(int value) {
    return value > 0 ? QString::number(value) : QString();
}

}  // namespace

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
    if (index.isValid()) {
        f |= Qt::ItemIsDragEnabled;
        if (m_editingEnabled && m_snapshot && m_snapshot->device.canWrite && editableField(index.column())) {
            f |= Qt::ItemIsEditable;
        }
    }
    return f;
}

int TrackTableModel::numericEditMaximum(int column) {
    switch (column) {
        case TrackNumber:
        case TrackCount:
        case DiscNumber:
        case DiscCount:
        case Year: return 9999;
        case Rating: return 5;
        default: return 0;
    }
}

bool TrackTableModel::setData(const QModelIndex& index, const QVariant& value, int role) {
    if (role != Qt::EditRole || !flags(index).testFlag(Qt::ItemIsEditable)) return false;
    const Track* track = trackAt(index.row());
    if (!track) return false;

    QVariant normalized;
    if (const int maximum = numericEditMaximum(index.column()); maximum > 0) {
        bool ok = false;
        const int number = value.toString().toInt(&ok);
        if (!ok || number < 0 || number > maximum) return false;
        normalized = number;
    } else {
        normalized = value.toString().trimmed();
    }
    if (normalized == data(index, Qt::EditRole)) return true;

    TrackEdit edit;
    edit.trackIds << track->id;
    edit.fields.insert(*editableField(index.column()), normalized);
    Q_EMIT trackEdited(edit);
    return true;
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
    return trackIdsMime(m_snapshot ? m_snapshot->device.mountPoint : QString(), ids);
}

QMimeData* TrackTableModel::trackIdsMime(const QString& mountPoint, const QList<quint64>& ids) {
    QByteArray data;
    QDataStream stream(&data, QIODevice::WriteOnly);
    stream << mountPoint << ids;
    auto* mime = new QMimeData;
    mime->setData(QString::fromLatin1(kTrackIdsMime), data);
    return mime;
}

QString TrackTableModel::dragMountPoint(const QMimeData* mime) {
    QDataStream stream(mime->data(QString::fromLatin1(kTrackIdsMime)));
    QString mountPoint;
    stream >> mountPoint;
    return mountPoint;
}

QList<quint64> TrackTableModel::decodeTrackIds(const QMimeData* mime) {
    QList<quint64> ids;
    if (!mime || !mime->hasFormat(QString::fromLatin1(kTrackIdsMime))) return ids;
    QDataStream stream(mime->data(QString::fromLatin1(kTrackIdsMime)));
    QString mountPoint;
    stream >> mountPoint >> ids;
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
    if (role == Qt::ForegroundRole || role == Qt::ToolTipRole) {
        const Track* track = index.isValid() ? trackAt(index.row()) : nullptr;
        if (track && track->missing) {
            if (role == Qt::ToolTipRole) return tr("File missing: %1").arg(track->localPath);
            return QApplication::palette().brush(QPalette::Disabled, QPalette::Text);
        }
    }
    if (!m_snapshot || !index.isValid() || index.row() >= m_rows.size()) return {};
    const Track& t = m_snapshot->tracks[m_rows[index.row()]];

    if (role == TrackIdRole) return QVariant::fromValue(t.id);

    if (role == SearchRole) {
        return QString(t.title + u'\n' + t.artist + u'\n' + t.album + u'\n' + t.albumArtist + u'\n' + t.genre +
                       u'\n' + t.composer);
    }

    if (role == Qt::EditRole && editableField(index.column())) {
        return data(index, numericEditMaximum(index.column()) > 0 ? SortRole : Qt::DisplayRole);
    }

    if (role == SortRole) {
        switch (index.column()) {
            case TrackNumber: return t.trackNumber;
            case TrackCount: return t.trackCount;
            case DiscNumber: return t.discNumber;
            case DiscCount: return t.discCount;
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
            case TrackCount:
            case DiscNumber:
            case DiscCount:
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
        case TrackNumber: return positiveNumber(t.trackNumber);
        case TrackCount: return positiveNumber(t.trackCount);
        case DiscNumber: return positiveNumber(t.discNumber);
        case DiscCount: return positiveNumber(t.discCount);
        case Title: return t.title;
        case Artist: return t.artist;
        case Album: return t.album;
        case AlbumArtist: return t.albumArtist;
        case Genre: return t.genre;
        case Composer: return t.composer;
        case Comment: return t.comment;
        case Length: return formatLength(t.lengthMs);
        case Year: return positiveNumber(t.year);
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
        case AlbumArtist: return tr("Album Artist");
        case Genre: return tr("Genre");
        case Composer: return tr("Composer");
        case Comment: return tr("Comment");
        case DiscNumber: return tr("Disc #");
        case DiscCount: return tr("Disc Count");
        case TrackCount: return tr("Track Count");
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
