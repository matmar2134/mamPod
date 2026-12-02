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

    static constexpr int LibraryRole = Qt::UserRole + 3;
    static constexpr int MasterRole = Qt::UserRole + 4;
    static constexpr int WritableRole = Qt::UserRole + 5;
    static constexpr int MountPointRole = Qt::UserRole + 6;

    explicit PlaylistSidebar(QWidget* parent = nullptr);

Q_SIGNALS:
    void tracksDropped(bool fromLibrary, bool toLibrary, quint64 playlistId, const QList<quint64>& trackIds);
    void filesDropped(bool toLibrary, quint64 playlistId, const QStringList& paths);

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
};

}  // namespace mampod
