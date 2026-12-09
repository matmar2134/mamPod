#include "app/AlbumGridView.h"
#include "app/Theme.h"

#include "app/AlbumDetailWidget.h"
#include "library/TrackTableModel.h"

#include <QAbstractScrollArea>
#include <QApplication>
#include <QContextMenuEvent>
#include <QDrag>
#include <QKeyEvent>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QStackedLayout>
#include <QVBoxLayout>

#include <algorithm>
#include <numeric>

namespace mampod {
namespace {

constexpr int gap = 12;
constexpr int caretHeight = 9;

}  // namespace

class AlbumGridView::Grid : public QAbstractScrollArea {
public:
    explicit Grid(AlbumGridView* owner) : QAbstractScrollArea(owner), m_owner(owner) {
        setObjectName(QStringLiteral("albumGrid"));
        viewport()->setObjectName(QStringLiteral("albumTiles"));
        setFocusPolicy(Qt::StrongFocus);
        setMouseTracking(true);
        viewport()->setMouseTracking(true);
        setFrameShape(QFrame::NoFrame);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    }

    void relayout() {
        m_panelHeight = panelTop() < 0 ? 0 : m_owner->m_detail->heightForWidth(panelWidth());
        const int panel = panelTop() < 0 ? 0
            : caretHeight + m_panelHeight + gap;
        const int rows = (m_owner->m_visible.size() + columns() - 1) / columns();
        verticalScrollBar()->setPageStep(viewport()->height());
        verticalScrollBar()->setSingleStep(32);
        verticalScrollBar()->setRange(0, qMax(0, gap + rows * rowHeight() + panel - viewport()->height()));
        positionPanel();
        viewport()->update();
    }

    void reveal(int index, bool showPanel = false) {
        if (index < 0) return;
        const int offset = verticalScrollBar()->value();
        const QRect tile = tileRect(index);
        const int bottom = showPanel ? panelTop() - offset + caretHeight + 150 : tile.bottom();
        if (tile.top() < gap) {
            verticalScrollBar()->setValue(offset + tile.top() - gap);
        } else if (bottom >= viewport()->height() - gap) {
            const int shift = bottom - viewport()->height() + gap + 1;
            verticalScrollBar()->setValue(offset + qMin(shift, tile.top() - gap));
        }
    }

    void updateCover(bool library, quint64 trackId) {
        if (library != m_owner->m_library || !isVisible()) return;
        visitVisible([this, trackId](int index, const QRect& tile) {
            if (m_owner->entry(index).cover.trackId == trackId) viewport()->update(tile.adjusted(-4, -4, 4, 4));
        });
        if (panelTop() >= 0 && m_owner->entry(m_owner->m_open).cover.trackId == trackId)
            viewport()->update();
    }

protected:
    void resizeEvent(QResizeEvent* event) override {
        QAbstractScrollArea::resizeEvent(event);
        relayout();
        reveal(m_owner->m_open);
    }

    void scrollContentsBy(int, int) override {
        positionPanel();
        viewport()->update();
    }

    void paintEvent(QPaintEvent* event) override {
        QPainter painter(viewport());
        painter.fillRect(event->rect(), palette().base());
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        visitVisible([&](int index, const QRect& tile) {
            if (event->rect().intersects(tile.adjusted(-4, -4, 4, 4))) paintTile(painter, index, tile);
        });
        if (panelTop() >= 0) {
            const int top = panelTop() - verticalScrollBar()->value();
            const int center = tileRect(m_owner->m_open).center().x();
            painter.setPen(Qt::NoPen);
            painter.setBrush(m_owner->m_detail->panelColor());
            painter.drawPolygon(QPolygon{{center, top}, {center - 10, top + caretHeight + 1},
                                          {center + 10, top + caretHeight + 1}});
        }
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton) return;
        setFocus();
        m_press = event->position().toPoint();
        m_pressedIndex = hit(m_press);
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        const QPoint pos = event->position().toPoint();
        const int hovered = hit(pos);
        if (hovered != m_hover) {
            m_hover = hovered;
            viewport()->update();
        }
        if (m_pressedIndex < 0 || !event->buttons().testFlag(Qt::LeftButton) ||
            (pos - m_press).manhattanLength() < QApplication::startDragDistance()) return;
        const int index = m_pressedIndex;
        m_pressedIndex = -1;
        auto* drag = new QDrag(this);
        drag->setMimeData(TrackTableModel::trackIdsMime(m_owner->m_snapshot->device.mountPoint,
                                                      m_owner->entry(index).album.trackIds));
        m_owner->select(index);
        drag->exec(Qt::CopyAction | Qt::MoveAction, Qt::CopyAction);
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton) return;
        const int index = m_pressedIndex;
        m_pressedIndex = -1;
        const QPoint pos = event->position().toPoint();
        if (index < 0 || hit(pos) != index) return;
        if (m_hover == index && playRect(tileRect(index)).contains(m_press) &&
            playRect(tileRect(index)).contains(pos)) {
            m_owner->select(index);
            m_owner->play(index);
        } else {
            m_owner->toggle(index);
        }
    }

    void mouseDoubleClickEvent(QMouseEvent* event) override {
        m_pressedIndex = -1;
        const int index = hit(event->position().toPoint());
        if (event->button() == Qt::LeftButton && index >= 0) m_owner->play(index);
    }

    void contextMenuEvent(QContextMenuEvent* event) override {
        const int index = event->reason() == QContextMenuEvent::Keyboard
            ? m_owner->m_selected : hit(event->pos());
        if (index < 0) return;
        m_owner->select(index);
        Q_EMIT m_owner->contextMenuRequested(m_owner->entry(index).album.trackIds,
            event->reason() == QContextMenuEvent::Keyboard
                ? viewport()->mapToGlobal(tileRect(index).center()) : event->globalPos());
        event->accept();
    }

    void keyPressEvent(QKeyEvent* event) override {
        const int count = m_owner->m_visible.size();
        if (!count) return;
        int next = m_owner->m_selected;
        switch (event->key()) {
        case Qt::Key_Left: --next; break;
        case Qt::Key_Right: ++next; break;
        case Qt::Key_Up: next -= columns(); break;
        case Qt::Key_Down: next += columns(); break;
        case Qt::Key_Return:
        case Qt::Key_Enter:
        case Qt::Key_Space: m_owner->toggle(qMax(0, next)); return;
        default: QAbstractScrollArea::keyPressEvent(event); return;
        }
        next = m_owner->m_selected < 0 ? 0 : qBound(0, next, count - 1);
        m_owner->select(next);
        reveal(next);
    }

    bool viewportEvent(QEvent* event) override {
        if (event->type() == QEvent::Leave) {
            m_hover = -1;
            viewport()->update();
        }
        return QAbstractScrollArea::viewportEvent(event);
    }

private:
    int panelWidth() const { return qMax(1, viewport()->width() - 2 * gap); }
    int coverSize() const { return qMin(m_owner->m_coverSize, panelWidth()); }
    int columns() const { return qMax(1, (panelWidth() + gap) / (coverSize() + gap)); }
    int columnLeft(int column) const {
        const int count = columns();
        const int unused = panelWidth() - count * coverSize() - (count - 1) * gap;
        return gap + column * (coverSize() + gap) + (count > 1 ? column * unused / (count - 1) : 0);
    }
    int textHeight() const { return fontMetrics().height() + 2; }
    int rowHeight() const { return coverSize() + 2 * textHeight() + gap + 4; }

    int panelTop() const {
        if (m_owner->m_open < 0 || m_owner->m_openMode != OpenMode::BelowRow) return -1;
        return gap + (m_owner->m_open / columns() + 1) * rowHeight();
    }

    QRect tileRect(int index) const {
        const int panel = panelTop();
        int y = gap + (index / columns()) * rowHeight();
        if (panel >= 0 && y >= panel)
            y += caretHeight + m_panelHeight + gap;
        const int x = columnLeft(index % columns());
        return {x, y - verticalScrollBar()->value(), coverSize(), rowHeight() - gap};
    }

    QRect playRect(const QRect& tile) const {
        const int size = qMin(36, coverSize() / 3);
        return {tile.right() - size - 6, tile.top() + coverSize() - size - 7, size, size};
    }

    int hit(const QPoint& pos) const {
        if (pos.x() < gap || pos.x() >= viewport()->width() - gap) return -1;
        int y = pos.y() + verticalScrollBar()->value();
        const int panel = panelTop();
        if (panel >= 0 && y >= panel) {
            y -= caretHeight + m_panelHeight + gap;
            if (y < panel) return -1;
        }
        if (y < gap) return -1;
        const int count = columns();
        const int first = ((y - gap) / rowHeight()) * count;
        const int last = qMin(first + count, m_owner->m_visible.size());
        for (int index = first; index < last; ++index)
            if (tileRect(index).contains(pos)) return index;
        return -1;
    }

    template<typename Visitor>
    void visitVisible(Visitor visit) const {
        const int offset = verticalScrollBar()->value();
        const int panel = panelTop();
        int start = offset;
        if (panel >= 0 && start > panel)
            start = qMax(panel, start - caretHeight - m_owner->m_detail->heightForWidth(panelWidth()) - gap);
        for (int index = qMax(0, (start - gap - 4) / rowHeight()) * columns();
             index < m_owner->m_visible.size(); ++index) {
            const QRect tile = tileRect(index);
            if (tile.top() - 4 >= viewport()->height()) break;
            if (tile.bottom() + 4 >= 0) visit(index, tile);
        }
    }

    void positionPanel() {
        if (panelTop() < 0 || m_owner->m_detail->parentWidget() != viewport()) return;
        m_owner->m_detail->setGeometry(gap, panelTop() + caretHeight - verticalScrollBar()->value(),
                                       panelWidth(), m_panelHeight);
    }

    void paintTile(QPainter& painter, int index, const QRect& tile) const {
        const auto& album = m_owner->entry(index);
        const QRect cover(tile.topLeft(), QSize(coverSize(), coverSize()));
        QPainterPath clip;
        clip.addRoundedRect(cover, 6, 6);
        painter.setPen(Qt::NoPen);
        for (int spread = 3; spread > 0; --spread) {
            painter.setBrush(QColor(0, 0, 0, 10));
            painter.drawRoundedRect(cover.adjusted(-spread, -spread + 1, spread, spread + 1), 6 + spread, 6 + spread);
        }
        painter.save();
        painter.setClipPath(clip);
        QColor placeholder = palette().color(QPalette::Text);
        placeholder.setAlphaF(0.08);
        painter.fillRect(cover, placeholder);
        QPixmap art;
        if (m_owner->m_cache && album.cover.trackId) art = m_owner->m_cache->cover(album.cover, coverSize());
        if (art.isNull()) {
            QFont note = font();
            note.setPixelSize(qMax(1, coverSize() / 3));
            painter.setFont(note);
            painter.setPen(palette().color(QPalette::Mid));
            painter.drawText(cover, Qt::AlignCenter, QStringLiteral("♫"));
        } else {
            const QSizeF size = art.deviceIndependentSize();
            painter.drawPixmap(QPointF(cover.x() + (cover.width() - size.width()) / 2,
                                       cover.y() + (cover.height() - size.height()) / 2), art);
        }
        painter.restore();
        if (index == m_owner->m_open || index == m_owner->m_selected) {
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(palette().highlight(), index == m_owner->m_open ? 3 : 2));
            painter.drawRoundedRect(cover.adjusted(-1, -1, 1, 1), 7, 7);
        }
        if (index == m_hover) {
            const QRect button = playRect(tile);
            painter.setPen(Qt::NoPen);
            painter.setBrush(palette().highlight());
            painter.drawEllipse(button);
            const QPoint c = button.center();
            painter.setBrush(palette().highlightedText());
            painter.drawPolygon(QPolygon{c + QPoint(-3, -6), c + QPoint(6, 0), c + QPoint(-3, 6)});
        }
        QFont bold = font();
        bold.setBold(true);
        painter.setFont(bold);
        painter.setPen(palette().color(QPalette::Text));
        const QRect title(tile.x(), cover.bottom() + 5, tile.width(), textHeight());
        painter.drawText(title, Qt::AlignLeft | Qt::AlignVCenter,
                         QFontMetrics(bold).elidedText(album.album.album, Qt::ElideRight, tile.width()));
        painter.setFont(font());
        painter.setPen(palette().color(QPalette::PlaceholderText));
        painter.drawText(title.translated(0, textHeight()), Qt::AlignLeft | Qt::AlignVCenter,
                         fontMetrics().elidedText(album.album.artist, Qt::ElideRight, tile.width()));
    }

    AlbumGridView* m_owner;
    QPoint m_press;
    int m_pressedIndex = -1;
    int m_hover = -1;
    int m_panelHeight = 0;
};

AlbumGridView::AlbumGridView(CoverCache* cache, QWidget* parent)
    : QWidget(parent), m_cache(cache), m_collator(QLocale().language() == QLocale::C
          ? QLocale(QLocale::English) : QLocale()), m_grid(new Grid(this)),
      m_page(new QWidget), m_stack(new QStackedLayout(this)),
      m_detail(new AlbumDetailWidget(cache, m_grid->viewport())) {
    if (!parent) Theme::style(*this);
    m_collator.setNumericMode(true);
    m_collator.setCaseSensitivity(Qt::CaseInsensitive);
    m_stack->addWidget(m_grid);
    auto* pageScroll = new QScrollArea(this);
    pageScroll->setFrameShape(QFrame::NoFrame);
    pageScroll->setWidgetResizable(true);
    pageScroll->setWidget(m_page);
    m_stack->addWidget(pageScroll);

    auto* pageLayout = new QVBoxLayout(m_page);
    auto* back = new QPushButton(tr("‹ Albums"), m_page);
    back->setObjectName(QStringLiteral("backToAlbums"));
    Theme::button(*back, Theme::Button::Pill);
    pageLayout->addWidget(back, 0, Qt::AlignLeft);
    pageLayout->addStretch();
    connect(back, &QPushButton::clicked, this, &AlbumGridView::closeAlbum);
    auto* escape = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    escape->setContext(Qt::WidgetWithChildrenShortcut);
    connect(escape, &QShortcut::activated, this, &AlbumGridView::closeAlbum);
    setFocusProxy(m_grid);
    m_detail->hide();

    connect(m_detail, &AlbumDetailWidget::playRequested, this, &AlbumGridView::playRequested);
    connect(m_detail, &AlbumDetailWidget::addToDeviceRequested, this, &AlbumGridView::addToDeviceRequested);
    connect(m_detail, &AlbumDetailWidget::contextMenuRequested, this, &AlbumGridView::contextMenuRequested);
    connect(m_detail, &AlbumDetailWidget::findArtworkRequested, this, &AlbumGridView::findArtworkRequested);
    connect(m_detail, &AlbumDetailWidget::selectionChanged, this, [this] {
        m_selected = m_open;
        m_grid->viewport()->update();
        Q_EMIT selectionChanged();
    });
    if (m_cache) {
        connect(m_cache, &CoverCache::coverReady, this, [this](bool library, quint64 id) {
            m_grid->updateCover(library, id);
        });
    }
}

void AlbumGridView::setAlbums(QList<AlbumGroup> albums, const IpodSnapshot& snapshot, bool library) {
    QHash<quint64, const Track*> tracks;
    tracks.reserve(snapshot.tracks.size());
    for (const Track& track : snapshot.tracks) tracks.insert(track.id, &track);
    const int gridScroll = m_grid->verticalScrollBar()->value();
    auto* pageScroll = qobject_cast<QScrollArea*>(m_stack->widget(1))->verticalScrollBar();
    const int detailScroll = pageScroll->value();
    const AlbumGroup selected = m_selected >= 0 ? entry(m_selected).album : AlbumGroup{};
    const AlbumGroup opened = m_open >= 0 ? entry(m_open).album : AlbumGroup{};
    m_snapshot = std::make_shared<const IpodSnapshot>(snapshot);
    m_library = library;
    m_open = -1;
    m_selected = -1;
    m_entries.clear();
    m_entries.reserve(albums.size());
    for (AlbumGroup& album : albums) {
        CoverRequest cover{library, album.artworkTrackId, {}, 0};
        if (const auto* art = tracks.value(album.artworkTrackId)) {
            cover.path = art->localPath;
            cover.modifiedMs = art->sourceModifiedMs;
        }
        QDateTime added;
        for (quint64 id : album.trackIds) {
            if (const auto* track = tracks.value(id); track && track->added > added) added = track->added;
        }
        m_entries.append(Entry{std::move(album), std::move(cover), std::move(added)});
    }
    const auto restore = [&albums = m_entries](const AlbumGroup& previous) {
        if (previous.trackIds.isEmpty()) return -1;
        const QSet<quint64> ids(previous.trackIds.begin(), previous.trackIds.end());
        for (int i = 0; i < albums.size(); ++i) {
            const auto& album = albums.at(i).album;
            if (album.album.compare(previous.album, Qt::CaseInsensitive) == 0 &&
                album.artist.compare(previous.artist, Qt::CaseInsensitive) == 0 &&
                std::any_of(album.trackIds.cbegin(), album.trackIds.cend(), [&ids](quint64 id) {
                    return ids.contains(id);
                })) return i;
        }
        return -1;
    };
    m_visible.clear();
    const int selectedEntry = restore(selected);
    const int openEntry = restore(opened);
    if (selectedEntry >= 0) {
        m_selected = m_visible.size();
        m_visible.append(selectedEntry);
    }
    if (openEntry >= 0) {
        m_open = m_visible.size();
        m_visible.append(openEntry);
        const QSignalBlocker blocker(m_detail);
        m_detail->setAlbum(m_entries.at(openEntry).album, *m_snapshot, m_library);
    }
    rebuild();
    m_grid->verticalScrollBar()->setValue(gridScroll);
    pageScroll->setValue(detailScroll);
}

void AlbumGridView::setFilterText(QString text) {
    text = text.trimmed();
    if (m_filter == text) return;
    m_filter = std::move(text);
    rebuild();
}

void AlbumGridView::setCoverSize(int px) {
    px = qBound(120, px, 260);
    if (m_coverSize == px) return;
    m_coverSize = px;
    m_grid->relayout();
    m_grid->reveal(m_open >= 0 ? m_open : m_selected);
}

void AlbumGridView::setSort(Sort sort) {
    if (m_sort == sort) return;
    m_sort = sort;
    rebuild();
}

void AlbumGridView::setOpenMode(OpenMode mode) {
    if (m_openMode == mode) return;
    m_openMode = mode;
    updateOpenMode();
}

void AlbumGridView::setCanAddToDevice(bool enabled) {
    if (m_canAdd == enabled) return;
    m_canAdd = enabled;
    m_detail->setCanAddToDevice(enabled);
    m_grid->relayout();
}

void AlbumGridView::setOnDeviceTrackIds(QSet<quint64> ids) {
    if (m_deviceIds == ids) return;
    m_deviceIds = std::move(ids);
    m_detail->setOnDeviceTrackIds(m_deviceIds);
    m_grid->relayout();
}

QList<quint64> AlbumGridView::selectedTrackIds() const {
    if (m_open >= 0 && m_open == m_selected) return m_detail->selectedTrackIds();
    if (m_selected >= 0) return entry(m_selected).album.trackIds;
    return {};
}

bool AlbumGridView::revealTrackAlbum(quint64 trackId) {
    for (int i = 0; i < m_visible.size(); ++i) {
        if (!entry(i).album.trackIds.contains(trackId)) continue;
        if (m_open != i) openAlbum(i);
        else select(i);
        if (m_openMode == OpenMode::Page) {
            qobject_cast<QScrollArea*>(m_stack->currentWidget())->verticalScrollBar()->setValue(0);
            m_page->findChild<QPushButton*>(QStringLiteral("backToAlbums"))->setFocus();
        } else {
            m_grid->reveal(i, true);
            m_grid->setFocus();
        }
        return true;
    }
    return false;
}

void AlbumGridView::rebuild() {
    const int selected = m_visible.value(m_selected, -1);
    const int opened = m_visible.value(m_open, -1);
    m_visible.clear();
    for (int i = 0; i < m_entries.size(); ++i) {
        const auto& album = m_entries.at(i).album;
        if (album.album.contains(m_filter, Qt::CaseInsensitive) ||
            album.artist.contains(m_filter, Qt::CaseInsensitive)) m_visible.append(i);
    }
    std::stable_sort(m_visible.begin(), m_visible.end(), [this](int left, int right) {
        const Entry& a = m_entries.at(left);
        const Entry& b = m_entries.at(right);
        if (m_sort == Sort::RecentlyAdded && a.added != b.added) return a.added > b.added;
        if (m_sort == Sort::Year && a.album.year != b.album.year) return a.album.year < b.album.year;
        if (m_sort == Sort::Title) {
            const int title = m_collator.compare(a.album.album, b.album.album);
            if (title) return title < 0;
        }
        const int artist = m_collator.compare(a.album.artist, b.album.artist);
        if (artist) return artist < 0;
        if (a.album.year != b.album.year) return a.album.year < b.album.year;
        return m_collator.compare(a.album.album, b.album.album) < 0;
    });
    m_selected = m_visible.indexOf(selected);
    m_open = m_visible.indexOf(opened);
    updateOpenMode();
    m_grid->reveal(m_selected);
    Q_EMIT selectionChanged();
}

void AlbumGridView::select(int index) {
    if (m_selected == index) return;
    m_selected = index;
    m_grid->viewport()->update();
    Q_EMIT selectionChanged();
}

void AlbumGridView::toggle(int index) {
    if (m_open == index) {
        closeAlbum();
        return;
    }
    openAlbum(index);
}

void AlbumGridView::openAlbum(int index) {
    m_selected = index;
    m_open = index;
    // Clearing the previous track list can signal while the new album is loading.
    const QSignalBlocker blocker(m_detail);
    m_detail->setAlbum(entry(index).album, *m_snapshot, m_library);
    updateOpenMode();
    m_grid->reveal(index, true);
    Q_EMIT selectionChanged();
}

void AlbumGridView::closeAlbum() {
    if (m_open < 0) return;
    const int opened = m_open;
    m_open = -1;
    updateOpenMode();
    m_grid->reveal(opened);
    m_grid->setFocus();
    Q_EMIT selectionChanged();
}

void AlbumGridView::updateOpenMode() {
    const bool page = m_open >= 0 && m_openMode == OpenMode::Page;
    auto* scroll = qobject_cast<QScrollArea*>(m_stack->widget(1));
    QWidget* parent = page ? m_page : m_grid->viewport();
    if (m_detail->parentWidget() != parent) {
        m_detail->setParent(parent);
        if (page) {
            auto* layout = qobject_cast<QVBoxLayout*>(m_page->layout());
            layout->insertWidget(1, m_detail);
            scroll->verticalScrollBar()->setValue(0);
        }
    }
    const bool enteringPage = page && m_stack->currentWidget() != scroll;
    m_stack->setCurrentWidget(page ? scroll : static_cast<QWidget*>(m_grid));
    m_detail->setVisible(m_open >= 0);
    m_grid->relayout();
    if (enteringPage) m_page->findChild<QPushButton*>(QStringLiteral("backToAlbums"))->setFocus();
}

void AlbumGridView::play(int index) {
    if (index >= 0) Q_EMIT playRequested(entry(index).album.trackIds, 0, false);
}

}  // namespace mampod
