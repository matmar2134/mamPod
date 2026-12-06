#pragma once

#include <QListWidget>

class QAction;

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

    static constexpr int BrowseViewRole = Qt::UserRole + 7;
    static constexpr int SectionRole = Qt::UserRole + 8;
    static constexpr int DeviceRowRole = Qt::UserRole + 9;
    static constexpr int PlaylistKindRole = Qt::UserRole + 10;

    enum class Icon { Clock, Person, Albums, Note, Tag, Device, Playlist, Smart, Duplicates };
    static constexpr int IconRole = Qt::UserRole + 11;

    static constexpr int ExpansionKeyRole = Qt::UserRole + 12;
    static constexpr int ExpandedRole = Qt::UserRole + 13;
    static constexpr int PlayableRole = Qt::UserRole + 14;

    static constexpr int DeviceChildRole = Qt::UserRole + 15;

    QListWidgetItem* addSection(const QString& title, const QString& key);
    void setDeviceRoot(QListWidgetItem* item);
    void applyExpansion();
    void setEjectAction(QAction* action);

    explicit PlaylistSidebar(QWidget* parent = nullptr);

Q_SIGNALS:
    void tracksDropped(bool fromLibrary, bool toLibrary, quint64 playlistId, const QList<quint64>& trackIds);
    void playRequested(int row);
    void filesDropped(bool toLibrary, quint64 playlistId, const QStringList& paths);

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    QAction* m_ejectAction = nullptr;
};

}  // namespace mampod
