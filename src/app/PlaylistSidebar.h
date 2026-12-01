#pragma once

#include <QListWidget>

namespace mampod {

// Playlist list that accepts songs dragged from the track table.
class PlaylistSidebar : public QListWidget {
    Q_OBJECT
public:
    static constexpr int PlaylistIndexRole = Qt::UserRole;      // index into IpodSnapshot::playlists
    static constexpr int PlaylistIdRole = Qt::UserRole + 1;     // libgpod id
    static constexpr int EditableRole = Qt::UserRole + 2;       // accepts songs

    explicit PlaylistSidebar(QWidget* parent = nullptr);

Q_SIGNALS:
    void tracksDropped(quint64 playlistId, const QList<quint64>& trackIds);

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
};

}  // namespace mampod
