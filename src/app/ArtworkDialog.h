#pragma once

#include "library/AlbumGroups.h"
#include "library/ArtworkLookup.h"

#include <QDialog>
#include <QImage>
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

class AlbumArtworkRow;
class CoverCache;

// Finds album artwork (images in the album folders, or online) and lets the
// person pick a cover per album. Nothing changes until Apply; then
// choices() says which songs get which image.
class ArtworkDialog : public QDialog {
    Q_OBJECT
public:
    struct Choice {
        QString album;
        QList<quint64> trackIds;
        QImage image;
    };

    enum class Scope { Missing, Selected, All };

    // `selected`: songs selected when the dialog was opened; with any, the
    // dialog starts with their albums.
    ArtworkDialog(const SnapshotPtr& source, const QSet<quint64>& selected, QWidget* parent = nullptr,
                  CoverCache* deviceCovers = nullptr);
    ~ArtworkDialog() override;

    QList<Choice> choices() const;

    // For tests.
    void setServiceUrls(const QString& musicBrainz, const QString& coverArtArchive);
    void setScope(Scope scope);
    void setOnline(bool online);
    void startSearch();
    bool searching() const { return m_lookup != nullptr; }
    int visibleAlbums() const;
    AlbumArtworkRow* rowFor(const QString& album) const;
    int candidateCount(const QString& album) const;
    void choose(const QString& album, int candidate);  // -1: keep the album as it is

    void reject() override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    enum class Type { All, Albums, Singles };
    void updateRows();
    void updateApply();
    void search(bool online);
    void stopSearch();
    void loadCurrentArtwork(AlbumArtworkRow* row);

    SnapshotPtr m_source;
    CoverCache* m_deviceCovers;
    QList<AlbumGroup> m_albums;
    QSet<quint64> m_selected;
    QList<AlbumArtworkRow*> m_rows;
    QString m_musicBrainzUrl;
    QString m_coverArtArchiveUrl;

    QComboBox* m_scope;
    QComboBox* m_type;
    QLineEdit* m_filter;
    QCheckBox* m_online;
    QPushButton* m_search;
    QVBoxLayout* m_rowsLayout;
    QLabel* m_empty;
    QLabel* m_status;
    QProgressBar* m_progress;
    QPushButton* m_apply;

    QPointer<ArtworkLookup> m_lookup;
    QList<int> m_searchRows;   // row index for each album in the running search
};

}  // namespace mampod
