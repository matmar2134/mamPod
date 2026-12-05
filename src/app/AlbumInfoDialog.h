#pragma once

#include "library/AlbumGroups.h"
#include "library/AlbumInfoLookup.h"

#include <QDialog>
#include <QHash>
#include <QList>
#include <QPointer>
#include <QSet>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QThread;
class QVBoxLayout;

namespace mampod {

class AlbumInfoRow;

// Looks up album tags on MusicBrainz and shows, per album, the release it
// matched and every tag that would change. Nothing changes until Apply; then
// edits() has the changes for the albums that are ticked.
class AlbumInfoDialog : public QDialog {
    Q_OBJECT
public:
    enum class Scope { Missing, Selected, All };

    // `selected`: songs selected when the dialog was opened; with any, the
    // dialog starts with their albums.
    AlbumInfoDialog(const SnapshotPtr& library, const QSet<quint64>& selected, QWidget* parent = nullptr);
    ~AlbumInfoDialog() override;

    QList<TrackEdit> edits() const;
    int albumsToChange() const;

    // Songs with a field missing that MusicBrainz can fill in.
    static bool missingInfo(const Track& song);

    // For tests.
    void setServiceUrl(const QString& musicBrainz);
    void setScope(Scope scope);
    void setFillMode(FillMode mode);
    void startSearch();
    bool searching() const { return m_lookup != nullptr; }
    int visibleAlbums() const;
    AlbumInfoRow* rowFor(const QString& album) const;
    int releaseCount(const QString& album) const;
    void chooseRelease(const QString& album, int release);
    void setAlbumChecked(const QString& album, bool checked);
    int changeCount(const QString& album) const;  // songs with changes; -1 if no such album
    void showReleases(const QString& album, const QList<ReleaseInfo>& releases);  // as if looked up

    void reject() override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    void updateRows();
    void updateApply();
    void stopSearch();

    SnapshotPtr m_library;
    QHash<quint64, Track> m_songs;
    QList<AlbumGroup> m_albums;
    QSet<quint64> m_selected;
    QList<AlbumInfoRow*> m_rows;
    QString m_musicBrainzUrl;

    QComboBox* m_scope;
    QLineEdit* m_filter;
    QCheckBox* m_replace;
    QPushButton* m_search;
    QLabel* m_empty;
    QLabel* m_status;
    QProgressBar* m_progress;
    QPushButton* m_apply;

    QPointer<AlbumInfoLookup> m_lookup;
    QList<int> m_searchRows;
};

}  // namespace mampod
