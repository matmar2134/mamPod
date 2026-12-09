#include "app/AlbumInfoDialog.h"

#include "app/Theme.h"
#include "library/Plural.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QSettings>
#include <QThread>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace mampod {

namespace {

const QString kReplaceSetting = QStringLiteral("albumInfo/replaceExisting");

QString fieldName(TrackField field) {
    switch (field) {
    case TrackField::Title: return QObject::tr("Title");
    case TrackField::Artist: return QObject::tr("Artist");
    case TrackField::AlbumArtist: return QObject::tr("Album Artist");
    case TrackField::Album: return QObject::tr("Album");
    case TrackField::Genre: return QObject::tr("Genre");
    case TrackField::Year: return QObject::tr("Year");
    case TrackField::TrackNumber: return QObject::tr("Track");
    case TrackField::TrackCount: return QObject::tr("Track Count");
    case TrackField::DiscNumber: return QObject::tr("Disc");
    case TrackField::DiscCount: return QObject::tr("Disc Count");
    case TrackField::Compilation: return QObject::tr("Compilation");
    default: return QObject::tr("Other");
    }
}

QString valueText(const QVariant& value) {
    if (value.typeId() == QMetaType::Bool) return value.toBool() ? QObject::tr("Yes") : QObject::tr("No");
    if (value.typeId() == QMetaType::Int || value.typeId() == QMetaType::LongLong)
        return value.toLongLong() > 0 ? QString::number(value.toLongLong()) : QObject::tr("(empty)");
    const QString text = value.toString();
    return text.isEmpty() ? QObject::tr("(empty)") : text;
}

// What's missing from an album, for its info line.
QString missingSummary(const QList<Track>& songs) {
    QStringList missing;
    auto any = [&](auto test) { return std::any_of(songs.begin(), songs.end(), test); };
    if (any([](const Track& t) { return t.year <= 0; })) missing << QObject::tr("year");
    if (any([](const Track& t) { return t.trackNumber <= 0 || t.trackCount <= 0; })) missing << QObject::tr("track numbers");
    if (any([](const Track& t) { return t.genre.trimmed().isEmpty(); })) missing << QObject::tr("genre");
    return missing.isEmpty() ? QString() : QObject::tr("Missing %1").arg(missing.join(QStringLiteral(", ")));
}

}  // namespace

// One album: the release it matched (with a picker for the others), and the
// tags that would change.
class AlbumInfoRow : public QWidget {
public:
    AlbumInfoRow(const AlbumGroup& album, const QList<Track>& songs, QWidget* parent)
        : QWidget(parent), group(album), songs(songs) {
        Theme::surface(*this, Theme::Surface::Card);
        auto* layout = new QVBoxLayout(this);
        Theme::spacing(*layout, Theme::padding, Theme::smallGap);

        auto* header = new QHBoxLayout;
        m_use = new QCheckBox(this);
        m_use->setEnabled(false);
        m_use->setToolTip(QObject::tr("Apply the changes to this album"));
        header->addWidget(m_use, 0, Qt::AlignTop);
        auto* titles = new QVBoxLayout;
        titles->setSpacing(2);
        titles->addWidget(Theme::label(group.album, Theme::Text::Section, this));
        QStringList details{group.artist};
        if (group.year > 0) details << QString::number(group.year);
        details << plural(group.trackIds.size(), "song", "songs");
        const QString missing = missingSummary(songs);
        if (!missing.isEmpty()) details << missing;
        titles->addWidget(Theme::label(details.join(QStringLiteral(" · ")), Theme::Text::Secondary, this));
        header->addLayout(titles, 1);
        layout->addLayout(header);

        auto* releaseRow = new QHBoxLayout;
        releaseRow->setContentsMargins(24, 0, 0, 0);
        m_releaseLabel = new QLabel(QObject::tr("MusicBrainz release"), this);
        releaseRow->addWidget(m_releaseLabel);
        m_release = new QComboBox(this);
        m_release->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        m_release->setMinimumContentsLength(40);
        releaseRow->addWidget(m_release, 1);
        m_open = new QLabel(this);
        m_open->setTextFormat(Qt::RichText);
        m_open->setOpenExternalLinks(true);
        releaseRow->addWidget(m_open);
        layout->addLayout(releaseRow);
        m_releaseLabel->hide();
        m_release->hide();

        auto* statusRow = new QHBoxLayout;
        statusRow->setContentsMargins(24, 0, 0, 0);
        m_status = new QLabel(this);
        m_status->setWordWrap(true);
        Theme::text(*m_status, Theme::Text::Secondary);
        statusRow->addWidget(m_status, 1);
        m_toggle = new QToolButton(this);
        m_toggle->setCheckable(true);
        m_toggle->setAutoRaise(true);
        Theme::button(*m_toggle, Theme::Button::Quiet);
        m_toggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        m_toggle->setArrowType(Qt::RightArrow);
        m_toggle->setText(QObject::tr("Show changes"));
        m_toggle->hide();
        statusRow->addWidget(m_toggle);
        layout->addLayout(statusRow);

        m_changes = new QTreeWidget(this);
        m_changes->setColumnCount(3);
        m_changes->setHeaderLabels({QObject::tr("Song and tag"), QObject::tr("Now"), QObject::tr("MusicBrainz")});
        m_changes->setRootIsDecorated(true);
        m_changes->setUniformRowHeights(true);
        Theme::list(*m_changes);
        m_changes->setMinimumHeight(160);
        m_changes->setMaximumHeight(260);
        m_changes->header()->setSectionResizeMode(QHeaderView::Stretch);
        m_changes->hide();
        layout->addWidget(m_changes);

        QObject::connect(m_toggle, &QToolButton::toggled, this, [this](bool on) {
            m_changes->setVisible(on);
            m_toggle->setArrowType(on ? Qt::DownArrow : Qt::RightArrow);
            m_toggle->setText(on ? QObject::tr("Hide changes") : QObject::tr("Show changes"));
        });
        QObject::connect(m_release, &QComboBox::currentIndexChanged, this, [this] {
            recompute();
            // A release picked by hand is one the person wants.
            if (m_use->isEnabled()) m_use->setChecked(true);
        });
        QObject::connect(m_use, &QCheckBox::toggled, this, [this] {
            if (onChange) onChange();
        });
        setStatus(QString());
    }

    const AlbumGroup group;
    const QList<Track> songs;
    bool searched = false;
    std::function<void()> onChange;

    void setStatus(const QString& text) { m_status->setText(text); }

    void setReleases(const QList<ReleaseInfo>& releases, const QString& error) {
        searched = error.isEmpty() || !releases.isEmpty();
        // Releases that would write the same tags (the same album pressed in
        // several countries) are shown once.
        m_releases.clear();
        QSet<QString> seen;
        for (const ReleaseInfo& r : releases) {
            QString key = r.title.toCaseFolded() + u'' + r.artist.toCaseFolded() + u'' +
                          QString::number(r.year) + u'' + r.genre.toCaseFolded();
            for (const ReleaseTrack& t : r.tracks)
                key += QStringLiteral("%1.%2 %3 %4").arg(t.disc).arg(t.number).arg(t.title.toCaseFolded(), t.artist.toCaseFolded());
            if (!seen.contains(key)) {
                seen.insert(key);
                m_releases.append(r);
            }
        }
        {
            const QSignalBlocker block(m_release);
            m_release->clear();
            for (const ReleaseInfo& r : std::as_const(m_releases)) {
                QString text = r.title;
                if (!r.artist.isEmpty()) text += QStringLiteral(" — ") + r.artist;
                if (!r.disambiguation.isEmpty()) text += QStringLiteral(" (%1)").arg(r.disambiguation);
                text += QStringLiteral(" · ") + r.summary();
                m_release->addItem(text);
            }
        }
        m_releaseLabel->setVisible(!m_releases.isEmpty());
        m_release->setVisible(!m_releases.isEmpty());
        if (m_releases.isEmpty()) {
            setStatus(error.isEmpty() ? QObject::tr("No match found on MusicBrainz") : error);
            return;
        }
        recompute();
        // A partial match needs an explicit choice before changing the album.
        const int matched = matchedCount(m_matches);
        m_use->setChecked(!m_proposed.isEmpty() && matched == songs.size());
        if (onChange) onChange();
    }

    void setMode(FillMode mode) {
        m_mode = mode;
        if (!m_releases.isEmpty()) recompute();
    }

    void chooseRelease(int index) {
        if (index < 0) {
            m_use->setChecked(false);
            return;
        }
        m_release->setCurrentIndex(index);
    }

    void setChecked(bool checked) {
        if (m_use->isEnabled()) m_use->setChecked(checked);
    }

    bool checked() const { return m_use->isEnabled() && m_use->isChecked(); }
    int releaseCount() const { return static_cast<int>(m_releases.size()); }
    int changedSongs() const { return static_cast<int>(m_proposed.size()); }
    QList<TrackEdit> edits() const { return checked() ? toEdits(m_proposed) : QList<TrackEdit>(); }

private:
    void recompute() {
        const int index = m_release->currentIndex();
        if (index < 0 || index >= m_releases.size()) return;
        const ReleaseInfo& release = m_releases[index];
        m_matches = matchSongs(songs, release);
        m_proposed = proposeChanges(songs, release, m_matches, m_mode);
        m_open->setText(QStringLiteral("<a href=\"%1\">%2</a>").arg(release.detailUrl(), QObject::tr("Open on MusicBrainz")));

        const int matched = matchedCount(m_matches);
        QString status = QObject::tr("%1 of %2 matched").arg(matched).arg(plural(songs.size(), "song", "songs"));
        if (m_proposed.isEmpty()) status += QObject::tr(" · nothing to change");
        else status += QObject::tr(" · changes to %1").arg(plural(m_proposed.size(), "song", "songs"));
        if (matched < songs.size())
            status += QObject::tr(". Check the release before applying.");
        setStatus(status);

        m_use->setEnabled(!m_proposed.isEmpty());
        if (m_proposed.isEmpty()) m_use->setChecked(false);
        m_toggle->setVisible(!m_proposed.isEmpty() || matched < songs.size());
        fillChanges(release);
        if (onChange) onChange();
    }

    void fillChanges(const ReleaseInfo& release) {
        m_changes->clear();
        QHash<quint64, const SongChanges*> byId;
        for (const SongChanges& c : std::as_const(m_proposed)) byId.insert(c.songId, &c);
        QHash<quint64, int> trackOf;
        for (const SongMatch& m : std::as_const(m_matches)) trackOf.insert(m.songId, m.trackIndex);

        // A change that's the same for every song (year, genre, album artist)
        // is listed once instead of under each song.
        QList<FieldChange> shared;
        if (songs.size() > 1 && m_proposed.size() == songs.size()) {
            for (const FieldChange& change : m_proposed.front().changes) {
                const bool everywhere = std::all_of(m_proposed.begin(), m_proposed.end(), [&](const SongChanges& c) {
                    return std::any_of(c.changes.begin(), c.changes.end(), [&](const FieldChange& other) {
                        return other.field == change.field && other.oldValue == change.oldValue &&
                               other.newValue == change.newValue;
                    });
                });
                if (everywhere) shared << change;
            }
        }
        auto isShared = [&](const FieldChange& change) {
            return std::any_of(shared.begin(), shared.end(), [&](const FieldChange& s) { return s.field == change.field; });
        };
        auto addChange = [](QTreeWidgetItem* parent, const FieldChange& change) {
            auto* child = new QTreeWidgetItem(parent);
            child->setText(0, fieldName(change.field));
            child->setText(1, valueText(change.oldValue));
            child->setText(2, valueText(change.newValue));
            child->setToolTip(1, child->text(1));
            child->setToolTip(2, child->text(2));
        };
        if (!shared.isEmpty()) {
            auto* all = new QTreeWidgetItem(m_changes);
            all->setText(0, QObject::tr("All %1 songs").arg(songs.size()));
            QFont bold = all->font(0);
            bold.setBold(true);
            all->setFont(0, bold);
            for (const FieldChange& change : std::as_const(shared)) addChange(all, change);
            all->setExpanded(true);
        }

        for (const Track& song : songs) {
            const int track = trackOf.value(song.id, -1);
            const SongChanges* changes = byId.value(song.id);
            const bool own = changes && std::any_of(changes->changes.begin(), changes->changes.end(),
                                                    [&](const FieldChange& c) { return !isShared(c); });
            if (!own && track >= 0) continue;
            auto* item = new QTreeWidgetItem(m_changes);
            QString name = song.title.isEmpty() ? QObject::tr("(untitled)") : song.title;
            if (track < 0) {
                item->setText(0, name);
                item->setText(1, QObject::tr("No matching track. Album tags can still change."));
                item->setForeground(1, m_changes->palette().color(QPalette::PlaceholderText));
                item->setFirstColumnSpanned(false);
            } else {
                const ReleaseTrack& t = release.tracks[track];
                item->setText(0, name);
                item->setText(2, release.discCount > 1 ? QObject::tr("Disc %1, track %2").arg(t.disc).arg(t.number)
                                                       : QObject::tr("Track %1").arg(t.number));
            }
            if (!changes) continue;
            for (const FieldChange& change : changes->changes)
                if (!isShared(change)) addChange(item, change);
            item->setExpanded(true);
        }
    }

    QLabel* m_releaseLabel;
    QComboBox* m_release;
    QLabel* m_open;
    QLabel* m_status;
    QToolButton* m_toggle;
    QTreeWidget* m_changes;
    QCheckBox* m_use;
    QList<ReleaseInfo> m_releases;
    QList<SongMatch> m_matches;
    QList<SongChanges> m_proposed;
    FillMode m_mode = FillMode::MissingOnly;
};

bool AlbumInfoDialog::missingInfo(const Track& t) {
    return t.year <= 0 || t.trackNumber <= 0 || t.trackCount <= 0 || t.genre.trimmed().isEmpty();
}

AlbumInfoDialog::AlbumInfoDialog(const SnapshotPtr& source, const QSet<quint64>& selected, QWidget* parent)
    : QDialog(parent), m_selected(selected) {
    setWindowTitle(tr("Album Info"));
    resize(920, 680);
    for (const Track& t : source->tracks) m_songs.insert(t.id, t);
    m_albums = groupAlbums(*source, nullptr, AlbumGrouping::AlbumsOnly);

    auto* layout = Theme::dialogLayout(*this, tr("Album Info"),
        tr("Review MusicBrainz matches before applying changes. Lookups send album and artist names to MusicBrainz."));
    auto* filters = Theme::card(*this);
    layout->addWidget(filters->parentWidget());
    auto* controls = new QHBoxLayout;
    controls->setSpacing(Theme::smallGap);
    m_scope = new QComboBox(this);
    m_scope->setAccessibleName(tr("Albums to look up"));
    int missing = 0;
    for (const AlbumGroup& a : std::as_const(m_albums)) {
        missing += std::any_of(a.trackIds.begin(), a.trackIds.end(),
                               [this](quint64 id) { return missingInfo(m_songs.value(id)); });
    }
    m_scope->addItem(tr("Albums with missing info (%L1)").arg(missing), static_cast<int>(Scope::Missing));
    if (!selected.isEmpty()) {
        const int count = static_cast<int>(groupAlbums(*source, &selected, AlbumGrouping::AlbumsOnly).size());
        m_scope->addItem(tr("Selected albums (%L1)").arg(count), static_cast<int>(Scope::Selected));
    }
    m_scope->addItem(tr("All albums (%L1)").arg(m_albums.size()), static_cast<int>(Scope::All));
    if (!selected.isEmpty()) m_scope->setCurrentIndex(1);
    controls->addWidget(m_scope);
    m_filter = new QLineEdit(this);
    m_filter->setProperty("mampodField", true);
    m_filter->setPlaceholderText(tr("Filter albums"));
    m_filter->setClearButtonEnabled(true);
    controls->addWidget(m_filter, 1);
    filters->addLayout(controls);

    auto* optionsRow = new QHBoxLayout;
    m_replace = new QCheckBox(tr("Also correct tags that differ from MusicBrainz"), this);
    m_replace->setToolTip(tr("Off: only empty tags are filled in. On: titles, artists and numbers that "
                             "differ are changed to MusicBrainz's too. Either way, you see every change first."));
    m_replace->setChecked(QSettings().value(kReplaceSetting, false).toBool());
    optionsRow->addWidget(m_replace);
    optionsRow->addStretch();
    m_search = new QPushButton(tr("Look Up"), this);
    optionsRow->addWidget(m_search);
    filters->addLayout(optionsRow);

    auto* scroll = new QScrollArea(this);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    auto* list = new QWidget(scroll);
    auto* rowsLayout = new QVBoxLayout(list);
    Theme::spacing(*rowsLayout, 0);
    m_empty = new QLabel(list);
    m_empty->setAlignment(Qt::AlignCenter);
    m_empty->setWordWrap(true);
    Theme::text(*m_empty, Theme::Text::Secondary);
    m_empty->setMargin(Theme::padding);
    rowsLayout->addWidget(m_empty);
    for (const AlbumGroup& album : std::as_const(m_albums)) {
        QList<Track> songs;
        for (quint64 id : album.trackIds) songs << m_songs.value(id);
        auto* row = new AlbumInfoRow(album, songs, list);
        row->setMode(m_replace->isChecked() ? FillMode::Everything : FillMode::MissingOnly);
        row->onChange = [this] { updateApply(); };
        row->hide();
        m_rows.append(row);
        rowsLayout->addWidget(row);
    }
    rowsLayout->addStretch();
    scroll->setWidget(list);
    layout->addWidget(scroll, 1);

    auto* bottom = new QHBoxLayout;
    m_status = new QLabel(this);
    Theme::text(*m_status, Theme::Text::Secondary);
    bottom->addWidget(m_status, 1);
    m_progress = new QProgressBar(this);
    m_progress->setMaximumWidth(200);
    m_progress->setTextVisible(false);
    m_progress->hide();
    bottom->addWidget(m_progress);
    auto* buttons = new QDialogButtonBox(this);
    m_apply = buttons->addButton(tr("Apply"), QDialogButtonBox::AcceptRole);
    m_apply->setAutoDefault(false);
    Theme::button(*buttons->addButton(QDialogButtonBox::Close), Theme::Button::Secondary);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    bottom->addWidget(buttons);
    layout->addLayout(bottom);

    connect(m_scope, &QComboBox::currentIndexChanged, this, [this] {
        updateRows();
        startSearch();
    });
    connect(m_filter, &QLineEdit::textChanged, this, [this] { updateRows(); });
    connect(m_replace, &QCheckBox::toggled, this, [this](bool on) {
        QSettings().setValue(kReplaceSetting, on);
        for (auto* row : std::as_const(m_rows)) row->setMode(on ? FillMode::Everything : FillMode::MissingOnly);
        updateApply();
    });
    connect(m_search, &QPushButton::clicked, this, [this] {
        if (m_lookup) stopSearch();
        else startSearch();
    });

    m_filter->setFocus();
    updateRows();
    updateApply();
    QMetaObject::invokeMethod(this, [this] { startSearch(); }, Qt::QueuedConnection);
}

AlbumInfoDialog::~AlbumInfoDialog() {
    stopSearch();
}

void AlbumInfoDialog::keyPressEvent(QKeyEvent* event) {
    if (m_filter->hasFocus() && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)) {
        event->accept();
        return;
    }
    QDialog::keyPressEvent(event);
}

void AlbumInfoDialog::reject() {
    const int albums = albumsToChange();
    if (albums > 0) {
        const auto answer = QMessageBox::question(
            this, tr("Album Info"),
            tr("Close without applying? The changes to %1 won't be saved.").arg(plural(albums, "album", "albums")),
            QMessageBox::Close | QMessageBox::Cancel, QMessageBox::Cancel);
        if (answer != QMessageBox::Close) return;
    }
    stopSearch();
    QDialog::reject();
}

void AlbumInfoDialog::setServiceUrl(const QString& musicBrainz) {
    m_musicBrainzUrl = musicBrainz;
}

void AlbumInfoDialog::setScope(Scope scope) {
    m_scope->setCurrentIndex(m_scope->findData(static_cast<int>(scope)));
}

void AlbumInfoDialog::setFillMode(FillMode mode) {
    m_replace->setChecked(mode == FillMode::Everything);
}

int AlbumInfoDialog::visibleAlbums() const {
    int n = 0;
    for (const auto* row : m_rows) n += !row->isHidden();
    return n;
}

AlbumInfoRow* AlbumInfoDialog::rowFor(const QString& album) const {
    for (auto* row : m_rows) {
        if (row->group.album == album) return row;
    }
    return nullptr;
}

int AlbumInfoDialog::releaseCount(const QString& album) const {
    const auto* row = rowFor(album);
    return row ? row->releaseCount() : -1;
}

void AlbumInfoDialog::chooseRelease(const QString& album, int release) {
    if (auto* row = rowFor(album)) row->chooseRelease(release);
}

void AlbumInfoDialog::setAlbumChecked(const QString& album, bool checked) {
    if (auto* row = rowFor(album)) row->setChecked(checked);
}

void AlbumInfoDialog::showReleases(const QString& album, const QList<ReleaseInfo>& releases) {
    if (auto* row = rowFor(album)) row->setReleases(releases, QString());
    updateApply();
}

int AlbumInfoDialog::changeCount(const QString& album) const {
    const auto* row = rowFor(album);
    return row ? row->changedSongs() : -1;
}

void AlbumInfoDialog::updateRows() {
    const auto scope = static_cast<Scope>(m_scope->currentData().toInt());
    const QString filter = m_filter->text().trimmed();
    int shown = 0;
    for (auto* row : std::as_const(m_rows)) {
        const AlbumGroup& a = row->group;
        bool visible =
            scope == Scope::All ||
            (scope == Scope::Missing && std::any_of(row->songs.begin(), row->songs.end(), &missingInfo)) ||
            (scope == Scope::Selected && std::any_of(a.trackIds.begin(), a.trackIds.end(),
                                                     [this](quint64 id) { return m_selected.contains(id); }));
        // A ticked album stays in the list when the scope changes, so its
        // changes don't disappear (the filter still applies).
        visible = visible || row->checked();
        if (visible && !filter.isEmpty())
            visible = a.album.contains(filter, Qt::CaseInsensitive) || a.artist.contains(filter, Qt::CaseInsensitive);
        row->setVisible(visible);
        shown += visible;
    }
    m_empty->setVisible(shown == 0);
    if (!m_lookup) m_search->setEnabled(shown > 0);
    if (m_albums.isEmpty()) m_empty->setText(tr("No albums with available songs."));
    else if (scope == Scope::Missing && filter.isEmpty()) m_empty->setText(tr("No album is missing info."));
    else m_empty->setText(tr("No albums to show."));
}

void AlbumInfoDialog::startSearch() {
    stopSearch();
    QList<AlbumInfoQuery> queries;
    m_searchRows.clear();
    for (int i = 0; i < m_rows.size(); ++i) {
        AlbumInfoRow* row = m_rows[i];
        if (row->isHidden() || row->searched) continue;
        queries.append({row->group.artist, row->group.album, row->group.year, row->songs});
        m_searchRows.append(i);
        row->setStatus(tr("Waiting…"));
    }
    if (queries.isEmpty()) {
        m_status->setText(visibleAlbums() ? tr("Search finished.") : QString());
        return;
    }

    auto* thread = new QThread;
    thread->setObjectName(QStringLiteral("AlbumInfoLookup"));
    auto* lookup = new AlbumInfoLookup;
    if (!m_musicBrainzUrl.isEmpty()) lookup->setServiceUrl(m_musicBrainzUrl);
    lookup->moveToThread(thread);
    connect(thread, &QThread::finished, lookup, &QObject::deleteLater);
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    m_lookup = lookup;

    const QList<int> rows = m_searchRows;
    connect(lookup, &AlbumInfoLookup::albumFound, this,
            [this, lookup, rows](int index, const QList<ReleaseInfo>& releases, const QString& error) {
                if (lookup != m_lookup || index < 0 || index >= rows.size()) return;
                m_rows[rows[index]]->setReleases(releases, error);
                if (index + 1 < rows.size()) m_rows[rows[index + 1]]->setStatus(tr("Searching…"));
                updateApply();
            });
    connect(lookup, &AlbumInfoLookup::progress, this, [this, lookup](int done, int total) {
        if (lookup != m_lookup) return;
        m_progress->setRange(0, total);
        m_progress->setValue(done);
        m_status->setText(tr("Looking up albums: %L1 of %L2").arg(done).arg(total));
    });
    connect(lookup, &AlbumInfoLookup::finished, this, [this, lookup] {
        if (lookup != m_lookup) return;
        m_lookup = nullptr;
        m_search->setEnabled(visibleAlbums() > 0);
        m_progress->hide();
        m_search->setText(tr("Look Up"));
        m_status->setText(tr("Search finished."));
    });

    // Queue worker cleanup after the dialog processes its last result.
    connect(lookup, &AlbumInfoLookup::finished, thread, &QThread::quit);
    thread->start();
    m_rows[rows.front()]->setStatus(tr("Searching…"));
    m_progress->setRange(0, static_cast<int>(queries.size()));
    m_progress->setValue(0);
    m_progress->show();
    m_search->setText(tr("Stop"));
    m_status->setText(tr("Looking up albums…"));
    QMetaObject::invokeMethod(lookup, [lookup, queries] { lookup->lookUp(queries); });
}

void AlbumInfoDialog::stopSearch() {
    if (!m_lookup) return;
    m_lookup->cancel();
    m_lookup = nullptr;
    for (int index : std::as_const(m_searchRows)) {
        AlbumInfoRow* row = m_rows[index];
        if (!row->searched) row->setStatus(QString());
    }
    m_search->setEnabled(visibleAlbums() > 0);
    m_progress->hide();
    m_search->setText(tr("Look Up"));
    m_status->setText(tr("Search stopped."));
}

int AlbumInfoDialog::albumsToChange() const {
    int n = 0;
    for (const auto* row : m_rows) n += row->checked();
    return n;
}

void AlbumInfoDialog::updateApply() {
    const int albums = albumsToChange();
    m_apply->setEnabled(albums > 0);
    Theme::button(*m_apply, albums > 0 ? Theme::Button::Primary : Theme::Button::Secondary);
    Theme::button(*m_search, albums > 0 ? Theme::Button::Secondary : Theme::Button::Primary);
    m_apply->setText(albums > 0 ? tr("Apply to %1").arg(plural(albums, "Album", "Albums")) : tr("Apply"));
}

QList<TrackEdit> AlbumInfoDialog::edits() const {
    QList<TrackEdit> out;
    for (const auto* row : m_rows) out << row->edits();
    return out;
}

}  // namespace mampod
