#include "app/AlbumCategoryPage.h"

#include "app/AlbumDetailWidget.h"

#include <QHBoxLayout>
#include <QListWidget>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QScopedValueRollback>

#include <utility>

#include <algorithm>

namespace mampod {

AlbumCategoryPage::AlbumCategoryPage(CoverCache* cache, BrowseView view, QWidget* parent)
    : QWidget(parent), m_cache(cache), m_view(view), m_list(new QListWidget(this)),
      m_scroll(new QScrollArea(this)) {
    setObjectName(view == BrowseView::Artists ? QStringLiteral("artistsPage") : QStringLiteral("genresPage"));
    m_list->setAccessibleName(browseViewName(view));
    m_list->setMaximumWidth(240);

    auto* content = new QWidget;
    m_layout = new QVBoxLayout(content);
    m_layout->setAlignment(Qt::AlignTop);
    m_scroll->setWidget(content);
    m_scroll->setWidgetResizable(true);

    auto* layout = new QHBoxLayout(this);
    layout->addWidget(m_list);
    layout->addWidget(m_scroll, 1);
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

    QHash<quint64, const Track*> tracks;
    tracks.reserve(snapshot->tracks.size());
    for (const auto& track : snapshot->tracks) tracks.insert(track.id, &track);
    for (int i = 0; i < albums.size(); ++i) {
        QSet<QString> seen;
        for (quint64 id : albums[i].trackIds) {
            const auto* track = tracks.value(id);
            if (!track) continue;
            QString name = m_view == BrowseView::Genres ? track->genre.trimmed() : track->albumArtist.trimmed();
            if (m_view == BrowseView::Artists && name.isEmpty()) name = track->artist.trimmed();
            if (name.isEmpty()) name = m_view == BrowseView::Genres ? tr("Unknown Genre") : tr("Unknown Artist");
            const QString key = name.toCaseFolded();
            if (seen.contains(key)) continue;
            seen.insert(key);
            auto& category = m_categories[key];
            if (category.name.isEmpty()) category.name = name;
            category.albums.append(i);
        }
    }
    filter();
}

void AlbumCategoryPage::setFilterText(const QString& text) {
    if (m_filter == text.trimmed()) return;
    m_filter = text.trimmed();
    filter();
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
    if (item) m_pending = m_categories.value(key).albums;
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
        auto* detail = new AlbumDetailWidget(m_cache, m_scroll->widget());
        detail->setCoverSize(120);
        detail->setTinted(m_tinted);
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
        m_layout->addWidget(detail);
    }
}

void AlbumCategoryPage::setTinted(bool tinted) {
    m_tinted = tinted;
    for (auto* detail : m_details) detail->setTinted(tinted);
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
