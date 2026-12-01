#pragma once

#include "device/ChangeSet.h"
#include "library/Track.h"

#include <QDialog>
#include <QHash>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;

namespace mampod {

// Edits the details of one or more songs. With several songs selected, fields
// whose values differ show "Mixed", and only fields the user changes are
// applied (to every selected song).
class TrackEditDialog : public QDialog {
    Q_OBJECT
public:
    TrackEditDialog(const QVector<Track>& tracks, QWidget* parent = nullptr);

    // The edit to apply, or an empty edit if nothing changed.
    TrackEdit edit() const;

private:
    QLineEdit* addText(TrackField field, const QString& label, const QStringList& values);
    QLineEdit* addNumber(TrackField field, const QStringList& values);

    QVector<Track> m_tracks;
    QHash<TrackField, QLineEdit*> m_text;
    QHash<TrackField, bool> m_dirty;
    QComboBox* m_rating = nullptr;
    bool m_ratingDirty = false;
    QCheckBox* m_compilation = nullptr;
    bool m_compilationDirty = false;
    QLabel* m_artworkLabel = nullptr;
    QString m_artworkFile;
    bool m_removeArtwork = false;
};

}  // namespace mampod
