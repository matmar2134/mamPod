#include "app/AlbumCategoryPage.h"

#include "app/AlbumDetailWidget.h"
#include "app/Theme.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QScopedValueRollback>

#include <utility>

#include <algorithm>

namespace mampod {

QString AlbumCategoryPage::artistName(const Track& track) {
    const QString albumArtist = track.albumArtist.trimmed();
    const QString artist = albumArtist.isEmpty() ? track.artist.trimmed() : albumArtist;
    return artist.isEmpty() ? tr("Unknown Artist") : artist;
}

AlbumCategoryPage::AlbumCategoryPage(CoverCache* cache, BrowseView view, QWidget* parent)
    : QWidget(parent), m_cache(cache), m_view(view), m_list(new QListWidget(this)),
      m_scroll(new QScrollArea(this)), m_heading(new QLabel(this)), m_counts(new QLabel(this)) {
    setObjectName(view == BrowseView::Artists ? QStringLiteral("artistsPage") : QStringLiteral("genresPage"));
    if (!parent) Theme::style(*this);
    m_list->setAccessibleName(browseViewName(view));
    m_list->setMaximumWidth(240);
    Theme::list(*m_list);

    auto* content = new QWidget;
    m_layout = new QVBoxLayout(content);
    // Keep albums at their natural height; the spare room goes below the last one.
    m_layout->addStretch(1);
    m_scroll->setWidget(content);
    m_scroll->setWidgetResizable(true);

    auto* layout = new QHBoxLayout(this);
    Theme::spacing(*layout, Theme::gap);
    layout->addWidget(m_list);
    auto* right = new QVBoxLayout;
    Theme::text(*m_heading, Theme::Text::Title);
    Theme::text(*m_counts, Theme::Text::Secondary);
    for (auto* label : {m_heading, m_counts}) {
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        label->hide();
        right->addWidget(label);
    }
    right->addWidget(m_scroll, 1);
    layout->addLayout(right, 1);
    connect(m_list, &QListWidget::currentItemChanged, this, &AlbumCategoryPage::selectCategory);
    connect(m_scroll->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int position) {
        if (position >= m_scroll->verticalScrollBar()->maximum() - m_scroll->viewport()->height())
            appendAlbums();
    });
}

void AlbumCategoryPage::setAlbums(const QList<AlbumGroup>& albums, const SnapshotPtr& snapshot) {
    m_snapshot = snapshot;
    m_albums = albums;
    m_categories.clear();
    m_displayedCategory.clear();
    m_heading->hide();
    m_counts->hide();

    QHash<quint64, const Track*> tracks;
    tracks.reserve(snapshot->tracks.size());
    for (const auto& track : snapshot->tracks) tracks.insert(track.id, &track);
    for (int i = 0; i < albums.size(); ++i) {
        QSet<QString> seen;
        for (quint64 id : albums[i].trackIds) {
            const auto* track = tracks.value(id);
            if (!track) continue;
            QStringList names;
            if (m_view == BrowseView::Genres) {
                // A tag like "Rock; Pop; Psychedelic" lists several genres; file
                // the song under each one.
                const QStringList parts = track->genre.split(u';', Qt::SkipEmptyParts);
                for (const QString& part : parts) {
                    const QString genre = part.trimmed();
                    if (!genre.isEmpty()) names.append(genre);
                }
                if (names.isEmpty()) names.append(tr("Unknown Genre"));
            } else {
                names.append(artistName(*track));
            }
            QSet<QString> songKeys;
            for (const QString& name : names) {
                const QString key = name.toCaseFolded();
                if (songKeys.contains(key)) continue;  // "Rock; rock" counts once
                songKeys.insert(key);
                auto& category = m_categories[key];
                ++category.songs;
                if (seen.contains(key)) continue;
                seen.insert(key);
                if (category.name.isEmpty()) category.name = name;
                category.albums.append(i);
            }
        }
    }
    filter();
}

void AlbumCategoryPage::setFilterText(const QString& text) {
    if (m_filter == text.trimmed()) return;
    m_filter = text.trimmed();
    filter();
}

bool AlbumCategoryPage::revealArtist(const QString& artist) {
    const QString key = artist.toCaseFolded();
    for (int row = 0; row < m_list->count(); ++row) {
        auto* item = m_list->item(row);
        if (item->data(Qt::UserRole).toString() != key) continue;
        m_list->setCurrentItem(item);
        m_list->scrollToItem(item);
        m_list->setFocus();
        return true;
    }
    return false;
}

void AlbumCategoryPage::filter() {
    QStringList keys;
    for (auto it = m_categories.cbegin(); it != m_categories.cend(); ++it) {
        if (it->name.contains(m_filter, Qt::CaseInsensitive)) keys.append(it.key());
    }
    QCollator collator;
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    collator.setNumericMode(true);
    std::sort(keys.begin(), keys.end(), [&](const QString& a, const QString& b) {
        return collator.compare(m_categories.value(a).name, m_categories.value(b).name) < 0;
    });

    const QString remembered = m_selectedCategory;
    const QSignalBlocker block(m_list);
    m_list->clear();
    QListWidgetItem* selected = nullptr;
    for (const QString& key : keys) {
        const auto& category = m_categories.value(key);
        auto* item = new QListWidgetItem(tr("%1 (%2)").arg(category.name).arg(category.albums.size()), m_list);
        item->setData(Qt::UserRole, key);
        item->setSizeHint(QSize(0, m_list->fontMetrics().height() + 10));
        if (key == remembered) selected = item;
    }
    if (!selected) selected = m_list->item(0);
    m_list->setCurrentItem(selected);
    selectCategory(selected);
    if (!remembered.isEmpty()) m_selectedCategory = remembered;
}

void AlbumCategoryPage::selectCategory(QListWidgetItem* item) {
    const QString key = item ? item->data(Qt::UserRole).toString() : QString();
    if (item) m_selectedCategory = key;
    if (key == m_displayedCategory && (item || m_details.isEmpty())) return;
    m_displayedCategory = key;
    m_pending.clear();
    m_selected.clear();
    for (auto* detail : std::exchange(m_details, {})) delete detail;
    m_next = 0;
    m_heading->setVisible(item != nullptr);
    m_counts->setVisible(item != nullptr);
    if (item) {
        const auto& category = m_categories.value(key);
        m_pending = category.albums;
        m_heading->setText(category.name);
        const auto albumCount = category.albums.size();
        const auto songCount = category.songs;
        m_counts->setText(tr("%1, %2")
            .arg(albumCount == 1 ? tr("1 album") : tr("%1 albums").arg(albumCount),
                 songCount == 1 ? tr("1 song") : tr("%1 songs").arg(songCount)));
    }
    m_scroll->verticalScrollBar()->setValue(0);
    appendAlbums();
    Q_EMIT selectionChanged();
}

void AlbumCategoryPage::appendAlbums() {
    if (m_appending) return;
    const QScopedValueRollback appending(m_appending, true);
    const qsizetype end = qMin(m_next + 8, m_pending.size());
    for (; m_next < end; ) {
        const int index = m_pending.at(m_next++);
        auto* detail = new AlbumDetailWidget(m_cache, m_scroll->widget(), true);
        detail->setCoverSize(120);
        detail->setCanAddToDevice(m_canAdd);
        detail->setOnDeviceTrackIds(m_onDevice);
        detail->setAlbum(m_albums.at(index), *m_snapshot, m_snapshot->device.isLibrary);
        connect(detail, &AlbumDetailWidget::selectionChanged, this, [this, detail] {
            m_selected = detail;
            Q_EMIT selectionChanged();
        });
        connect(detail, &AlbumDetailWidget::playRequested, this, &AlbumCategoryPage::playRequested);
        connect(detail, &AlbumDetailWidget::addToDeviceRequested, this, &AlbumCategoryPage::addToDeviceRequested);
        connect(detail, &AlbumDetailWidget::findArtworkRequested, this, &AlbumCategoryPage::findArtworkRequested);
        connect(detail, &AlbumDetailWidget::contextMenuRequested, this, [this, detail](const auto& ids, QPoint pos) {
            m_selected = detail;
            Q_EMIT selectionChanged();
            Q_EMIT contextMenuRequested(ids, pos);
        });
        m_details.append(detail);
        m_layout->insertWidget(m_layout->count() - 1, detail);  // before the stretch
    }
}

void AlbumCategoryPage::setDeviceState(bool canAdd, const QSet<quint64>& ids) {
    if (m_canAdd == canAdd && m_onDevice == ids) return;
    m_canAdd = canAdd;
    m_onDevice = ids;
    for (auto* detail : m_details) {
        detail->setCanAddToDevice(canAdd);
        detail->setOnDeviceTrackIds(ids);
    }
}

QList<quint64> AlbumCategoryPage::selectedTrackIds() const {
    return m_selected ? m_selected->selectedTrackIds() : QList<quint64>{};
}

}  // namespace mampod
