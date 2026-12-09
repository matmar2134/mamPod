#include "app/IdentifySongsDialog.h"

#include "app/Preferences.h"
#include "app/Theme.h"
#include "library/LibrarySession.h"

#include <QDialogButtonBox>
#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace mampod {
namespace {

QString number(int value) {
    return value > 0 ? QString::number(value) : QString();
}

} // namespace

IdentifySongsDialog::IdentifySongsDialog(LibrarySession* library, const QList<Track>& tracks, const QString& userKey,
                                         QWidget* parent)
    : QDialog(parent), m_tracks(tracks), m_suggestions(tracks.size()), m_results(new QTreeWidget(this)),
      m_status(new QLabel(tr("Identifying selected songs…"), this)), m_progress(new QProgressBar(this)),
      m_buttons(new QDialogButtonBox(QDialogButtonBox::Apply | QDialogButtonBox::Cancel, this)) {
    setWindowTitle(tr("Identify by Sound"));
    resize(900, 420);

    m_results->setHeaderLabels({tr("File"), tr("Title"), tr("Artist"), tr("Album"), tr("Track"), tr("Year"), tr("Status")});
    m_results->setRootIsDecorated(false);
    m_results->setUniformRowHeights(true);
    Theme::list(*m_results);
    m_results->header()->setSectionResizeMode(QHeaderView::Interactive);
    m_results->setColumnWidth(0, 220);
    m_results->setColumnWidth(4, 55);
    m_results->setColumnWidth(5, 55);
    for (const auto& track : tracks) {
        auto* row = new QTreeWidgetItem(m_results);
        row->setText(0, QFileInfo(track.localPath).fileName());
        row->setToolTip(0, track.localPath);
        row->setText(6, tr("Waiting…"));
    }

    m_progress->setRange(0, int(tracks.size()));
    auto* layout = Theme::dialogLayout(*this, tr("Identify by Sound"));
    auto* statusCard = Theme::card(*this);
    statusCard->addWidget(m_status);
    statusCard->addWidget(m_progress);
    layout->addWidget(statusCard->parentWidget());
    if (tracks.isEmpty()) {
        layout->addWidget(Theme::label(tr("Select songs in your library to identify them."), Theme::Text::Secondary, this), 1);
        m_results->hide();
    } else {
        layout->addWidget(m_results, 1);
    }
    layout->addWidget(m_buttons);

    auto* apply = m_buttons->button(QDialogButtonBox::Apply);
    Theme::button(*apply, Theme::Button::Primary);
    Theme::button(*m_buttons->button(QDialogButtonBox::Cancel), Theme::Button::Secondary);
    apply->setEnabled(false);
    connect(apply, &QPushButton::clicked, this, &QDialog::accept);
    connect(m_buttons, &QDialogButtonBox::rejected, this, &IdentifySongsDialog::reject);
    connect(m_results, &QTreeWidget::itemChanged, this, [this] { if (!m_running) updateApply(); });
    connect(library, &LibrarySession::soundSuggestionFound, this, &IdentifySongsDialog::showResult);
    connect(library, &LibrarySession::soundIdentificationFinished, this, &IdentifySongsDialog::finish);
    const int processingThreads = Preferences::load().addOptions.processingThreads;
    QMetaObject::invokeMethod(library, [library, tracks, userKey, cancel = m_cancel, processingThreads] {
        library->identifySongs(tracks, userKey, cancel, processingThreads);
    });
}

IdentifySongsDialog::~IdentifySongsDialog() {
    *m_cancel = true;
}

void IdentifySongsDialog::showResult(int index, const SoundSuggestion& suggestion) {
    if (*m_cancel) return;
    m_suggestions[index] = suggestion;
    auto* row = m_results->topLevelItem(index);
    const auto& track = m_tracks.at(index);
    const auto edit = suggestion.editFor(track);
    const QStringList proposed{suggestion.title, suggestion.artist, suggestion.album,
                               number(suggestion.trackNumber), number(suggestion.year)};
    const QStringList current{track.title, track.artist, track.album, number(track.trackNumber), number(track.year)};
    for (int i = 0; i < proposed.size(); ++i) {
        row->setText(i + 1, proposed.at(i));
        if (!proposed.at(i).isEmpty() && proposed.at(i) != current.at(i))
            row->setToolTip(i + 1, tr("Current: %1").arg(current.at(i).isEmpty() ? tr("(empty)") : current.at(i)));
    }
    QString status = tr("No match");
    if (!suggestion.error.isEmpty()) {
        status = suggestion.error;
    } else if (!edit.fields.isEmpty()) {
        status = tr("Match");
        row->setCheckState(0, Qt::Unchecked);
    } else if (!suggestion.title.isEmpty() || !suggestion.artist.isEmpty() || !suggestion.album.isEmpty()) {
        status = tr("Already up to date");
    }
    row->setText(6, status);
    row->setToolTip(6, status);
    m_progress->setValue(index + 1);
}

void IdentifySongsDialog::finish(bool needsUserKey) {
    m_running = false;
    m_needsUserKey = needsUserKey && !*m_cancel;
    if (*m_cancel || m_needsUserKey) {
        QDialog::reject();
        return;
    }
    m_status->setText(tr("Check the songs whose suggested tags you want to save."));
    updateApply();
}

void IdentifySongsDialog::updateApply() {
    for (int i = 0; i < m_results->topLevelItemCount(); ++i) {
        if (m_results->topLevelItem(i)->checkState(0) == Qt::Checked) {
            m_buttons->button(QDialogButtonBox::Apply)->setEnabled(true);
            return;
        }
    }
    m_buttons->button(QDialogButtonBox::Apply)->setEnabled(false);
}

void IdentifySongsDialog::reject() {
    if (!m_running) {
        QDialog::reject();
        return;
    }
    *m_cancel = true;
    m_status->setText(tr("Cancelling identification…"));
    m_buttons->button(QDialogButtonBox::Cancel)->setEnabled(false);
}

QList<TrackEdit> IdentifySongsDialog::edits(QStringList& changedFiles) const {
    QList<TrackEdit> result;
    for (int i = 0; i < m_tracks.size(); ++i) {
        if (m_results->topLevelItem(i)->checkState(0) != Qt::Checked) continue;
        const auto& track = m_tracks.at(i);
        const auto& suggestion = m_suggestions.at(i);
        const QFileInfo file(track.localPath);
        if (!file.isFile() || file.size() != suggestion.size ||
            file.lastModified().toMSecsSinceEpoch() != suggestion.modifiedMs) {
            changedFiles.append(file.fileName());
            continue;
        }
        result.append(suggestion.editFor(track));
    }
    return result;
}

} // namespace mampod
