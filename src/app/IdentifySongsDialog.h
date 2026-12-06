#pragma once

#include "library/AcoustIdLookup.h"

#include <QDialog>

#include <memory>

class QDialogButtonBox;
class QLabel;
class QProgressBar;
class QTreeWidget;

namespace mampod {

class LibrarySession;

class IdentifySongsDialog : public QDialog {
    Q_OBJECT
public:
    IdentifySongsDialog(LibrarySession* library, const QList<Track>& tracks, const QString& userKey, QWidget* parent);
    ~IdentifySongsDialog() override;

    bool needsUserKey() const { return m_needsUserKey; }
    QList<TrackEdit> edits(QStringList& changedFiles) const;

    void reject() override;

private:
    void showResult(int index, const SoundSuggestion& suggestion);
    void finish(bool needsUserKey);
    void updateApply();

    QList<Track> m_tracks;
    QList<SoundSuggestion> m_suggestions;
    QTreeWidget* m_results;
    QLabel* m_status;
    QProgressBar* m_progress;
    QDialogButtonBox* m_buttons;
    std::shared_ptr<std::atomic<bool>> m_cancel = std::make_shared<std::atomic<bool>>(false);
    bool m_running = true;
    bool m_needsUserKey = false;
};

} // namespace mampod
