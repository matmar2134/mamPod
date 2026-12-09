#include "app/ArtworkDialog.h"

#include "app/CoverCache.h"
#include "app/Theme.h"
#include "library/Plural.h"
#include "media/TagReader.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFutureWatcher>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QImageReader>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QThread>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <cmath>

namespace mampod {

namespace {

constexpr int kCurrentSize = 96;
constexpr int kTileImage = 112;
const QString kOnlineSetting = QStringLiteral("artwork/searchOnline");

QPixmap placeholder(int size, const QString& text, const QPalette& palette) {
    QPixmap pixmap(size, size);
    pixmap.fill(palette.color(QPalette::AlternateBase));
    QPainter p(&pixmap);
    p.setPen(palette.color(QPalette::Midlight));
    p.drawRect(0, 0, size - 1, size - 1);
    p.setPen(palette.color(QPalette::PlaceholderText));
    p.drawText(QRect(4, 4, size - 8, size - 8), Qt::AlignCenter | Qt::TextWordWrap, text);
    return pixmap;
}

QPixmap thumbnail(const QImage& image, int size) {
    return QPixmap::fromImage(image.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation));
}

}  // namespace

// One album: its current cover, what was found, and which one to use.
class AlbumArtworkRow : public QWidget {
public:
    AlbumArtworkRow(const AlbumGroup& album, QWidget* parent) : QWidget(parent), group(album) {
        Theme::surface(*this, Theme::Surface::Card);
        auto* layout = new QHBoxLayout(this);
        Theme::spacing(*layout);

        m_current = new QLabel(this);
        m_current->setFixedSize(kCurrentSize, kCurrentSize);
        m_current->setAlignment(Qt::AlignCenter);
        m_current->setPixmap(placeholder(kCurrentSize, group.withArtwork ? tr("Loading…") : tr("No artwork"), palette()));
        m_current->setToolTip(tr("Current artwork"));
        layout->addWidget(m_current, 0, Qt::AlignTop);

        auto* text = new QVBoxLayout;
        text->setSpacing(2);
        text->addWidget(Theme::label(group.album, Theme::Text::Section, this));
        QStringList details{group.artist};
        if (group.year > 0) details << QString::number(group.year);
        details << plural(group.trackIds.size(), "song", "songs");
        text->addWidget(Theme::label(details.join(QStringLiteral(" · ")), Theme::Text::Secondary, this));
        m_status = new QLabel(this);
        m_status->setWordWrap(true);
        Theme::text(*m_status, Theme::Text::Secondary);
        text->addWidget(m_status);
        text->addStretch();
        auto* choose = new QPushButton(tr("Choose File…"), this);
        Theme::button(*choose, Theme::Button::Secondary);
        choose->setToolTip(tr("Use an image file from your computer"));
        connect(choose, &QPushButton::clicked, this, [this] { chooseFile(); });
        text->addWidget(choose, 0, Qt::AlignLeft);
        auto* textBox = new QWidget(this);
        textBox->setLayout(text);
        textBox->setFixedWidth(230);
        layout->addWidget(textBox);

        m_tiles = new QGridLayout;
        m_tiles->setSpacing(8);
        layout->addLayout(m_tiles);
        layout->setAlignment(m_tiles, Qt::AlignTop);
        layout->addStretch();
        setStatus(currentStatus());
    }

    const AlbumGroup group;
    bool searched = false;
    bool searchedOnline = false;
    bool searchPending = false;

    QString currentStatus() const {
        if (group.hasArtwork()) return tr("Has artwork");
        if (group.missingArtwork()) return tr("No artwork");
        return tr("Some songs have artwork");
    }

    void setStatus(const QString& text) { m_status->setText(text); }

    void setCurrent(const QImage& image) {
        m_current->setPixmap(image.isNull() ? placeholder(kCurrentSize, tr("No artwork"), palette())
                                            : thumbnail(image, kCurrentSize));
    }

    // Results of a search; a cover is picked for albums without artwork.
    void setCandidates(const QList<ArtworkCandidate>& found, const QString& error) {
        searched = error.isEmpty();
        // For albums, put square covers first. For singles, keep the order
        // from the lookup so exact title and artist matches stay first.
        auto offSquare = [](const ArtworkCandidate& c) {
            const QSize s = c.originalSize;
            if (s.isEmpty()) return 1.0;
            const double off = std::abs(double(s.width()) / s.height() - 1.0);
            return off <= 0.02 ? 0.0 : off;
        };
        QList<ArtworkCandidate> ordered = found;
        if (!group.single)
            std::stable_sort(ordered.begin(), ordered.end(),
                             [&](const ArtworkCandidate& a, const ArtworkCandidate& b) { return offSquare(a) < offSquare(b); });
        for (const ArtworkCandidate& c : ordered) {
            if (std::none_of(m_candidates.begin(), m_candidates.end(),
                             [&](const ArtworkCandidate& existing) { return existing.image == c.image; }))
                addCandidate(c);
        }
        if (!error.isEmpty()) setStatus(error);
        else if (m_candidates.isEmpty())
            setStatus(group.missingArtwork() ? tr("No artwork found") : currentStatus() + tr(" · no other covers found"));
        else setStatus(currentStatus() + QStringLiteral(" · ") +
                       plural(m_candidates.size(), "cover found", "covers found"));
        // Only albums with no artwork at all get a cover picked for them:
        // replacing the artwork some songs already have is the person's call.
        if (!m_suggested && m_chosen < 0 && group.missingArtwork()) {
            // The first one that isn't blurry: folder images come first, then
            // the closest online match.
            for (int i = 0; i < m_candidates.size(); ++i) {
                if (!m_candidates[i].lowResolution()) {
                    m_suggested = true;
                    choose(i);
                    break;
                }
            }
        }
    }

    int candidateCount() const { return static_cast<int>(m_candidates.size()); }
    int chosen() const { return m_chosen; }
    QImage chosenImage() const { return m_chosen >= 0 ? m_candidates[m_chosen].image : QImage(); }

    void choose(int index) {
        m_chosen = index;
        for (int i = 0; i < m_buttons.size(); ++i) {
            const QSignalBlocker block(m_buttons[i]);
            m_buttons[i]->setChecked(i == index);
        }
        if (onChange) onChange();
    }

    std::function<void()> onChange;

private:
    void addCandidate(const ArtworkCandidate& candidate) {
        const int index = static_cast<int>(m_candidates.size());
        m_candidates.append(candidate);
        auto* button = new QToolButton(this);
        button->setCheckable(true);
        button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        button->setIconSize(QSize(kTileImage, kTileImage));
        button->setIcon(QIcon(thumbnail(candidate.image, kTileImage)));
        button->setFixedWidth(kTileImage + 24);
        button->setAutoRaise(true);
        Theme::button(*button, Theme::Button::Quiet);
        const QSize size = candidate.originalSize;
        QString caption = QStringLiteral("%1 × %2").arg(size.width()).arg(size.height());
        if (candidate.lowResolution()) caption += QStringLiteral(" ⚠");
        // Online: the release title, so similar covers can be told apart.
        const QString source = candidate.source == ArtworkCandidate::Source::Folder
                                   ? candidate.description
                                   : candidate.description.section(QStringLiteral(" — "), 0, 0);
        caption += u'\n' + button->fontMetrics().elidedText(source, Qt::ElideRight, kTileImage + 16);
        button->setText(caption);
        QString tip = QStringLiteral("<b>%1</b><br>%2 × %3 pixels")
                          .arg(candidate.description.toHtmlEscaped())
                          .arg(size.width())
                          .arg(size.height());
        if (candidate.lowResolution()) tip += tr("<br>Low resolution: it may look blurry.");
        if (!candidate.detailUrl.isEmpty()) tip += tr("<br>Right-click to open it on MusicBrainz.");
        button->setToolTip(tip);
        // Click to use it; click again to keep the album as it is.
        connect(button, &QToolButton::clicked, this, [this, index](bool checked) { choose(checked ? index : -1); });
        if (!candidate.detailUrl.isEmpty()) {
            button->setContextMenuPolicy(Qt::CustomContextMenu);
            const QUrl url(candidate.detailUrl);
            connect(button, &QWidget::customContextMenuRequested, this, [this, button, url](const QPoint& pos) {
                QMenu menu(this);
                menu.addAction(tr("Open on MusicBrainz"), this, [url] { QDesktopServices::openUrl(url); });
                menu.exec(button->mapToGlobal(pos));
            });
        }
        m_buttons.append(button);
        constexpr int columns = 3;
        m_tiles->addWidget(button, index / columns, index % columns, Qt::AlignTop);
    }

    void chooseFile() {
        const QString path = QFileDialog::getOpenFileName(
            this, tr("Choose Artwork for “%1”").arg(group.album),
            group.folders.isEmpty() ? QString() : group.folders.front(),
            tr("Images (*.jpg *.jpeg *.png *.bmp *.webp)"));
        if (path.isEmpty()) return;
        QImageReader reader(path);
        reader.setAutoTransform(true);
        const QImage image = reader.read();
        if (image.isNull()) {
            QMessageBox::warning(this, tr("Choose Artwork"), tr("“%1” could not be read as an image.")
                                                                   .arg(QDir::toNativeSeparators(path)));
            return;
        }
        ArtworkCandidate candidate;
        candidate.source = ArtworkCandidate::Source::Folder;
        candidate.description = QFileInfo(path).fileName();
        candidate.originalSize = image.size();
        candidate.image = prepareArtwork(image);
        addCandidate(candidate);
        choose(static_cast<int>(m_candidates.size()) - 1);
    }

    QLabel* m_current;
    QLabel* m_status;
    QGridLayout* m_tiles;
    QList<ArtworkCandidate> m_candidates;
    QList<QToolButton*> m_buttons;
    int m_chosen = -1;
    bool m_suggested = false;
};

ArtworkDialog::ArtworkDialog(const SnapshotPtr& source, const QSet<quint64>& selected, QWidget* parent,
                             CoverCache* deviceCovers)
    : QDialog(parent), m_source(source), m_deviceCovers(deviceCovers), m_selected(selected) {
    setWindowTitle(tr("Album Artwork"));
    resize(900, 640);
    m_albums = groupAlbums(*source, nullptr, AlbumGrouping::AlbumsAndSingles);

    auto* layout = Theme::dialogLayout(*this, tr("Album Artwork"),
        tr("Choose a cover to apply, or click it again to clear the selection. Covers are saved at up to %1 × %1 pixels.")
            .arg(kArtworkMaxSide));
    auto* filters = Theme::card(*this);
    layout->addWidget(filters->parentWidget());
    auto* controls = new QHBoxLayout;
    controls->setSpacing(Theme::smallGap);
    m_scope = new QComboBox(this);
    m_scope->setAccessibleName(tr("Music to find artwork for"));
    int missing = 0;
    for (const AlbumGroup& a : std::as_const(m_albums)) missing += !a.hasArtwork();
    m_scope->addItem(tr("Missing artwork (%L1)").arg(missing), static_cast<int>(Scope::Missing));
    if (!selected.isEmpty()) {
        const int count = static_cast<int>(groupAlbums(*source, &selected, AlbumGrouping::AlbumsAndSingles).size());
        m_scope->addItem(tr("Selected albums and singles (%L1)").arg(count), static_cast<int>(Scope::Selected));
    }
    m_scope->addItem(tr("All albums and singles (%L1)").arg(m_albums.size()), static_cast<int>(Scope::All));
    if (!selected.isEmpty()) m_scope->setCurrentIndex(1);
    controls->addWidget(m_scope);
    m_type = new QComboBox(this);
    m_type->setObjectName(QStringLiteral("artworkType"));
    m_type->setAccessibleName(tr("Release type"));
    m_type->addItem(tr("All"), static_cast<int>(Type::All));
    m_type->addItem(tr("Albums"), static_cast<int>(Type::Albums));
    m_type->addItem(tr("Singles"), static_cast<int>(Type::Singles));
    controls->addWidget(m_type);
    m_filter = new QLineEdit(this);
    m_filter->setProperty("mampodField", true);
    m_filter->setPlaceholderText(tr("Filter by title or artist"));
    m_filter->setClearButtonEnabled(true);
    controls->addWidget(m_filter, 1);
    filters->addLayout(controls);

    auto* searchRow = new QHBoxLayout;
    m_online = new QCheckBox(tr("Also search online (MusicBrainz and Cover Art Archive)"), this);
    m_online->setToolTip(tr("The album or song title and artist are sent to musicbrainz.org to find covers."));
    m_online->setChecked(QSettings().value(kOnlineSetting, true).toBool());
    searchRow->addWidget(m_online);
    searchRow->addStretch();
    m_search = new QPushButton(tr("Find Artwork"), this);
    searchRow->addWidget(m_search);
    filters->addLayout(searchRow);

    auto* scroll = new QScrollArea(this);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    auto* list = new QWidget(scroll);
    m_rowsLayout = new QVBoxLayout(list);
    Theme::spacing(*m_rowsLayout, 0);
    m_empty = new QLabel(list);
    m_empty->setAlignment(Qt::AlignCenter);
    m_empty->setWordWrap(true);
    Theme::text(*m_empty, Theme::Text::Secondary);
    m_empty->setMargin(Theme::padding);
    m_rowsLayout->addWidget(m_empty);
    for (const AlbumGroup& album : std::as_const(m_albums)) {
        auto* row = new AlbumArtworkRow(album, list);
        row->onChange = [this] { updateApply(); };
        row->hide();
        m_rows.append(row);
        m_rowsLayout->addWidget(row);
    }
    m_rowsLayout->addStretch();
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
        search(false);
    });
    connect(m_type, &QComboBox::currentIndexChanged, this, [this] {
        updateRows();
        search(false);
    });
    connect(m_filter, &QLineEdit::textChanged, this, [this] { updateRows(); });
    connect(m_online, &QCheckBox::toggled, this, [](bool on) { QSettings().setValue(kOnlineSetting, on); });
    connect(m_search, &QPushButton::clicked, this, [this] {
        if (m_lookup) stopSearch();
        else startSearch();
    });

    m_filter->setFocus();
    updateRows();
    updateApply();
    // Check folders right away. The person can choose what to search before
    // any requests are sent to MusicBrainz.
    QMetaObject::invokeMethod(this, [this] { if (!m_lookup) search(false); }, Qt::QueuedConnection);
}

ArtworkDialog::~ArtworkDialog() {
    stopSearch();
}

void ArtworkDialog::keyPressEvent(QKeyEvent* event) {
    if (m_filter->hasFocus() && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)) {
        event->accept();
        return;
    }
    QDialog::keyPressEvent(event);
}

void ArtworkDialog::reject() {
    // Choices would be lost: ask first.
    int chosen = 0;
    for (const auto* row : std::as_const(m_rows)) chosen += row->chosen() >= 0;
    if (chosen > 0) {
        const auto answer = QMessageBox::question(
            this, tr("Album Artwork"),
            tr("Close without applying? The selected covers won't be saved."),
            QMessageBox::Close | QMessageBox::Cancel, QMessageBox::Cancel);
        if (answer != QMessageBox::Close) return;
    }
    stopSearch();
    QDialog::reject();
}

void ArtworkDialog::setServiceUrls(const QString& musicBrainz, const QString& coverArtArchive) {
    m_musicBrainzUrl = musicBrainz;
    m_coverArtArchiveUrl = coverArtArchive;
}

void ArtworkDialog::setScope(Scope scope) {
    m_scope->setCurrentIndex(m_scope->findData(static_cast<int>(scope)));
}

void ArtworkDialog::setOnline(bool online) {
    m_online->setChecked(online);
}

int ArtworkDialog::visibleAlbums() const {
    int n = 0;
    for (const auto* row : m_rows) n += !row->isHidden();
    return n;
}

AlbumArtworkRow* ArtworkDialog::rowFor(const QString& album) const {
    for (auto* row : m_rows) {
        if (row->group.album == album) return row;
    }
    return nullptr;
}

int ArtworkDialog::candidateCount(const QString& album) const {
    const auto* row = rowFor(album);
    return row ? row->candidateCount() : -1;
}

void ArtworkDialog::choose(const QString& album, int candidate) {
    if (auto* row = rowFor(album)) row->choose(candidate);
}

void ArtworkDialog::updateRows() {
    const auto scope = static_cast<Scope>(m_scope->currentData().toInt());
    const auto type = static_cast<Type>(m_type->currentData().toInt());
    const QString filter = m_filter->text().trimmed();
    int shown = 0;
    for (auto* row : std::as_const(m_rows)) {
        const AlbumGroup& a = row->group;
        bool visible = scope == Scope::All ||
                       (scope == Scope::Missing && !a.hasArtwork()) ||
                       (scope == Scope::Selected &&
                        std::any_of(a.trackIds.begin(), a.trackIds.end(),
                                    [this](quint64 id) { return m_selected.contains(id); }));
        // An album with a cover picked stays in the list when the scope
        // changes, so a choice doesn't disappear (the filter still applies).
        visible = visible || row->chosen() >= 0;
        visible = visible && (type == Type::All || a.single == (type == Type::Singles));
        if (visible && !filter.isEmpty())
            visible = a.album.contains(filter, Qt::CaseInsensitive) || a.artist.contains(filter, Qt::CaseInsensitive);
        row->setVisible(visible);
        if (visible) {
            ++shown;
            loadCurrentArtwork(row);
        }
    }
    m_empty->setVisible(shown == 0);
    if (!m_lookup) m_search->setEnabled(shown > 0);
    m_empty->setText(tr("No matching albums or singles."));
}

void ArtworkDialog::loadCurrentArtwork(AlbumArtworkRow* row) {
    if (!row->group.artworkTrackId || row->property("artworkRequested").toBool()) return;
    row->setProperty("artworkRequested", true);
    if (!m_source->device.isLibrary && m_deviceCovers) {
        const CoverRequest request{false, row->group.artworkTrackId, {}, 0};
        const auto current = m_deviceCovers->cover(request, kCurrentSize);
        if (!current.isNull() || m_deviceCovers->isMissing(request)) {
            row->setCurrent(current.toImage());
        } else {
            connect(m_deviceCovers, &CoverCache::coverReady, row, [cache = m_deviceCovers, row, request]
                    (bool library, quint64 id) {
                if (!library && id == request.trackId) row->setCurrent(cache->cover(request, kCurrentSize).toImage());
            });
        }
        return;
    }
    const int index = m_source->indexOf(row->group.artworkTrackId);
    if (index < 0) return;
    const QString path = m_source->tracks[index].filePath(m_source->device.mountPoint);
    auto* watcher = new QFutureWatcher<QImage>(row);
    connect(watcher, &QFutureWatcher<QImage>::finished, row, [row, watcher] {
        row->setCurrent(watcher->result());
        watcher->deleteLater();
    });
    watcher->setFuture(QtConcurrent::run([path] {
        AudioTags tags;
        QImage image;
        if (TagReader::read(QDir::toNativeSeparators(path), &tags) && !tags.artwork.isEmpty())
            image.loadFromData(tags.artwork);
        return image.isNull() ? image : image.scaled(kCurrentSize, kCurrentSize, Qt::KeepAspectRatio,
                                                     Qt::SmoothTransformation);
    }));
}

void ArtworkDialog::startSearch() {
    search(m_online->isChecked());
}

void ArtworkDialog::search(bool online) {
    stopSearch();
    QList<AlbumQuery> queries;
    m_searchRows.clear();
    for (int i = 0; i < m_rows.size(); ++i) {
        AlbumArtworkRow* row = m_rows[i];
        if (row->isHidden() || (row->searched && (!online || row->searchedOnline))) continue;
        const AlbumGroup& a = row->group;
        queries.append({a.artist, a.album, a.year, static_cast<int>(a.trackIds.size()), a.folders, a.single});
        m_searchRows.append(i);
        row->searchPending = true;
        row->setStatus(tr("Waiting…"));
    }
    if (queries.isEmpty()) {
        m_status->setText(visibleAlbums() ? tr("Search finished.") : QString());
        return;
    }

    auto* thread = new QThread;
    thread->setObjectName(QStringLiteral("ArtworkLookup"));
    auto* lookup = new ArtworkLookup;
    if (!m_musicBrainzUrl.isEmpty()) lookup->setServiceUrls(m_musicBrainzUrl, m_coverArtArchiveUrl);
    lookup->moveToThread(thread);
    connect(thread, &QThread::finished, lookup, &QObject::deleteLater);
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    m_lookup = lookup;

    const QList<int> rows = m_searchRows;
    connect(lookup, &ArtworkLookup::albumFound, this,
            [this, lookup, rows, online](int index, const QList<ArtworkCandidate>& candidates, const QString& error) {
                if (lookup != m_lookup || index < 0 || index >= rows.size()) return;
                AlbumArtworkRow* row = m_rows[rows[index]];
                row->searchPending = false;
                row->setCandidates(candidates, error);
                row->searchedOnline = online && error.isEmpty();
                if (index + 1 < rows.size()) m_rows[rows[index + 1]]->setStatus(tr("Searching…"));
                updateApply();
            });
    connect(lookup, &ArtworkLookup::progress, this, [this, lookup](int done, int total) {
        if (lookup != m_lookup) return;
        m_progress->setRange(0, total);
        m_progress->setValue(done);
        m_status->setText(tr("Looking for artwork: %L1 of %L2").arg(done).arg(total));
    });
    connect(lookup, &ArtworkLookup::finished, this, [this, lookup] {
        if (lookup != m_lookup) return;
        m_lookup = nullptr;
        m_search->setEnabled(visibleAlbums() > 0);
        m_progress->hide();
        m_search->setText(tr("Find Artwork"));
        m_status->setText(tr("Search finished."));
    });

    // Queue worker cleanup after the dialog processes its last result.
    connect(lookup, &ArtworkLookup::finished, thread, &QThread::quit);
    thread->start();
    m_rows[rows.front()]->setStatus(tr("Searching…"));
    m_progress->setRange(0, static_cast<int>(queries.size()));
    m_progress->setValue(0);
    m_progress->show();
    m_search->setText(tr("Stop"));
    m_status->setText(tr("Looking for artwork…"));
    QMetaObject::invokeMethod(lookup, [lookup, queries, online] { lookup->lookUp(queries, online); });
}

void ArtworkDialog::stopSearch() {
    if (!m_lookup) return;
    m_lookup->cancel();
    m_lookup = nullptr;
    for (int index : std::as_const(m_searchRows)) {
        AlbumArtworkRow* row = m_rows[index];
        if (row->searchPending) row->setStatus(row->currentStatus());
        row->searchPending = false;
    }
    m_search->setEnabled(visibleAlbums() > 0);
    m_progress->hide();
    m_search->setText(tr("Find Artwork"));
    m_status->setText(tr("Search stopped."));
}

void ArtworkDialog::updateApply() {
    int chosen = 0;
    bool includesSingles = false;
    for (const auto* row : std::as_const(m_rows)) {
        if (row->chosen() < 0) continue;
        ++chosen;
        includesSingles |= row->group.single;
    }
    m_apply->setEnabled(chosen > 0);
    Theme::button(*m_apply, chosen > 0 ? Theme::Button::Primary : Theme::Button::Secondary);
    Theme::button(*m_search, chosen > 0 ? Theme::Button::Secondary : Theme::Button::Primary);
    if (!chosen) m_apply->setText(tr("Apply"));
    else if (includesSingles) m_apply->setText(tr("Apply (%L1)").arg(chosen));
    else m_apply->setText(tr("Apply to %1").arg(plural(chosen, "Album", "Albums")));
}

QList<ArtworkDialog::Choice> ArtworkDialog::choices() const {
    QList<Choice> out;
    for (const auto* row : m_rows) {
        if (row->chosen() < 0) continue;
        out.append({row->group.album, row->group.trackIds, row->chosenImage()});
    }
    return out;
}

}  // namespace mampod
