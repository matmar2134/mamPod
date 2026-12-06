#include "app/AlbumDetailWidget.h"

#include "app/ThemeRefresh.h"

#include "library/TrackTableModel.h"

#include <QDrag>
#include <QGridLayout>
#include <QHelpEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QResizeEvent>
#include <QStyledItemDelegate>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>

namespace mampod {
namespace {

constexpr int padding = 12;
constexpr int twoColumnWidth = 640;
enum TrackRole { NumberRole = Qt::UserRole, DurationRole, ArtistRole };

class TrackDelegate : public QStyledItemDelegate {
public:
    explicit TrackDelegate(bool compact, QObject* parent) : QStyledItemDelegate(parent), m_compact(compact) {}

    bool helpEvent(QHelpEvent* event, QAbstractItemView* view, const QStyleOptionViewItem& option,
                   const QModelIndex& index) override {
        if (!event || event->type() != QEvent::ToolTip) return false;
        const auto title = index.data().toString();
        const auto artist = index.data(ArtistRole).toString();
        const auto full = trackText(index);
        const int width = titleRect(option, index).width();
        const auto metrics = option.fontMetrics;
        if (metrics.horizontalAdvance(m_compact ? full : title) > width ||
            (!m_compact && metrics.horizontalAdvance(artist) > width)) {
            QToolTip::showText(event->globalPos(), full.toHtmlEscaped(), view->viewport(), option.rect);
            return true;
        }
        QToolTip::hideText();
        return false;
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        const bool selected = option.state.testFlag(QStyle::State_Selected);
        const auto role = selected ? QPalette::HighlightedText : QPalette::Text;
        const QRect row = option.rect.adjusted(2, 1, -4, -1);
        if (selected) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(option.palette.highlight());
            painter->drawRoundedRect(row, 5, 5);
        } else if (option.state.testFlag(QStyle::State_MouseOver)) {
            QColor hover = option.palette.color(role);
            hover.setAlpha(24);
            painter->setPen(Qt::NoPen);
            painter->setBrush(hover);
            painter->drawRoundedRect(row, 5, 5);
        }
        if (!selected && index.row() + 1 < index.model()->rowCount()) {
            // A hairline between songs, as in iTunes.
            QColor line = option.palette.color(QPalette::Text);
            line.setAlpha(28);
            painter->setPen(line);
            painter->drawLine(QPointF(row.left() + 4, option.rect.bottom() + 0.5),
                              QPointF(row.right(), option.rect.bottom() + 0.5));
        }
        QColor muted = option.palette.color(role);
        if (!selected) muted.setAlpha(170);
        const auto duration = index.data(DurationRole).toString();
        const auto artist = index.data(ArtistRole).toString();
        const int durationWidth = option.fontMetrics.horizontalAdvance(duration) + 8;
        const QRect number(row.left() + 4, row.top(), 28, row.height());
        const QRect time(row.right() - durationWidth, row.top(), durationWidth - 4, row.height());
        const QRect title = titleRect(option, index);
        painter->setPen(muted);
        painter->drawText(number, Qt::AlignVCenter | Qt::AlignRight, index.data(NumberRole).toString());
        painter->drawText(time, Qt::AlignVCenter | Qt::AlignRight, duration);
        if (!m_compact && !artist.isEmpty()) {
            painter->drawText(title.adjusted(0, title.height() / 2 - 1, 0, 0),
                              Qt::AlignLeft | Qt::AlignVCenter,
                              option.fontMetrics.elidedText(artist, Qt::ElideRight, title.width()));
        }
        painter->setPen(option.palette.color(role));
        painter->drawText(m_compact || artist.isEmpty() ? title : title.adjusted(0, 0, 0, -title.height() / 2),
                          Qt::AlignLeft | Qt::AlignVCenter,
                          option.fontMetrics.elidedText(m_compact ? trackText(index) : index.data().toString(),
                                                        Qt::ElideRight, title.width()));
        painter->restore();
    }

private:
    static QString trackText(const QModelIndex& index) {
        const auto title = index.data().toString();
        const auto artist = index.data(ArtistRole).toString();
        return artist.isEmpty() ? title : AlbumDetailWidget::tr("%1 — %2").arg(title, artist);
    }

    static QRect titleRect(const QStyleOptionViewItem& option, const QModelIndex& index) {
        const int durationWidth = option.fontMetrics.horizontalAdvance(index.data(DurationRole).toString()) + 8;
        return option.rect.adjusted(41, 1, -durationWidth - 11, -1);
    }

    const bool m_compact;
};

QPushButton* makeButton(const QString& text, const QString& name, QWidget* parent) {
    auto* button = new QPushButton(text, parent);
    button->setObjectName(name);
    button->setCursor(Qt::PointingHandCursor);
    return button;
}

}  // namespace

class AlbumDetailWidget::MetaLabel : public QLabel {
public:
    explicit MetaLabel(QWidget* parent) : QLabel(parent) {
        setTextFormat(Qt::PlainText);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    }

    void setMetadata(const QString& text, const QString& fullText) {
        m_text = text;
        m_fullText = fullText;
        updateText();
    }

protected:
    void resizeEvent(QResizeEvent* event) override {
        QLabel::resizeEvent(event);
        updateText();
    }

private:
    void updateText() {
        const QString display = fontMetrics().elidedText(m_text, Qt::ElideRight, contentsRect().width());
        setText(display);
        setToolTip(display == m_fullText ? QString() : m_fullText.toHtmlEscaped());
    }

    QString m_text;
    QString m_fullText;
};

class AlbumDetailWidget::TrackList : public QListWidget {
public:
    explicit TrackList(AlbumDetailWidget* detail) : QListWidget(detail), m_detail(detail) {}

protected:
    void startDrag(Qt::DropActions) override {
        const auto ids = m_detail->selectedTrackIds();
        if (ids.isEmpty()) return;
        auto* drag = new QDrag(this);
        drag->setMimeData(TrackTableModel::trackIdsMime(m_detail->m_mountPoint, ids));
        drag->exec(Qt::CopyAction | Qt::MoveAction, Qt::CopyAction);
    }

private:
    AlbumDetailWidget* m_detail;
};

AlbumDetailWidget::AlbumDetailWidget(CoverCache* cache, QWidget* parent, bool compactTracks)
    : QWidget(parent), m_compactTracks(compactTracks), m_cache(cache), m_cover(new QLabel(this)), m_title(new QLabel(this)),
      m_artist(new QLabel(this)), m_meta(new MetaLabel(this)), m_badge(new QLabel(tr("On iPod"), this)),
      m_findArtwork(makeButton(tr("Missing artwork"), QStringLiteral("findAlbumArtwork"), this)),
      m_add(makeButton(tr("Add to iPod"), QStringLiteral("addAlbumToDevice"), this)),
      m_tracks(new TrackList(this)) {
    setObjectName(QStringLiteral("albumDetail"));
    followThemeChanges(this, [this] { updateCover(); });  // rebuilds the sheet from the new palette
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(padding, padding, padding, padding);
    layout->setSpacing(padding);

    m_header = new QHBoxLayout;
    m_header->setSpacing(padding);
    m_cover->setFixedSize(m_coverSize, m_coverSize);
    m_header->addWidget(m_cover, 0, Qt::AlignTop);
    auto* info = m_info = new QVBoxLayout;
    info->setContentsMargins(0, 0, 0, 0);
    info->setSpacing(5);
    m_header->addLayout(info, 1);
    m_title->setWordWrap(true);
    m_title->setTextFormat(Qt::PlainText);
    QFont titleFont = font();
    titleFont.setBold(true);
    titleFont.setPixelSize(22);
    m_title->setFont(titleFont);
    info->addWidget(m_title);
    m_artist->setObjectName(QStringLiteral("albumArtist"));
    m_artist->setTextFormat(Qt::PlainText);
    m_artist->setWordWrap(true);
    QFont artistFont = font();
    artistFont.setPixelSize(17);
    m_artist->setFont(artistFont);
    info->addWidget(m_artist);
    info->addWidget(m_meta);
    auto* extras = new QHBoxLayout;
    m_badge->setObjectName(QStringLiteral("onDeviceBadge"));
    extras->addWidget(m_badge);
    extras->addWidget(m_findArtwork);
    extras->addStretch();
    info->addLayout(extras);
    m_badge->hide();
    m_findArtwork->hide();

    m_buttons = new QGridLayout;
    auto* play = makeButton(tr("Play"), QStringLiteral("playAlbum"), this);
    auto* shuffle = makeButton(tr("Shuffle"), QStringLiteral("shuffleAlbum"), this);
    auto* more = makeButton(QStringLiteral("⋯"), QStringLiteral("albumMore"), this);
    more->setAccessibleName(tr("Album actions"));
    m_buttons->addWidget(play, 0, 0);
    m_buttons->addWidget(shuffle, 0, 1);
    m_buttons->addWidget(m_add, 0, 2);
    m_buttons->addWidget(more, 0, 3);
    m_buttons->setColumnStretch(4, 1);
    info->addLayout(m_buttons);
    info->addStretch();
    layout->addLayout(m_header);
    m_add->hide();

    m_tracks->setObjectName(QStringLiteral("albumTracks"));
    m_tracks->setViewMode(QListView::IconMode);
    m_tracks->setFlow(QListView::TopToBottom);
    m_tracks->setWrapping(true);
    m_tracks->setMovement(QListView::Static);
    m_tracks->setResizeMode(QListView::Adjust);
    m_tracks->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_tracks->setDragEnabled(true);
    m_tracks->setDragDropMode(QAbstractItemView::DragOnly);
    m_tracks->setFrameShape(QFrame::NoFrame);
    m_tracks->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_tracks->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_tracks->setItemDelegate(new TrackDelegate(m_compactTracks, m_tracks));
    m_tracks->viewport()->setAutoFillBackground(false);
    m_tracks->setStyleSheet(QStringLiteral("QListWidget { background: transparent; }"));
    layout->addWidget(m_tracks);
    layout->addStretch();

    connect(play, &QPushButton::clicked, this, [this] { Q_EMIT playRequested(m_ids, 0, false); });
    connect(shuffle, &QPushButton::clicked, this, [this] { Q_EMIT playRequested(m_ids, 0, true); });
    connect(m_add, &QPushButton::clicked, this, [this] { Q_EMIT addToDeviceRequested(selectedTrackIds()); });
    connect(m_findArtwork, &QPushButton::clicked, this, [this] { Q_EMIT findArtworkRequested(m_ids); });
    connect(more, &QPushButton::clicked, this, [this, more] {
        Q_EMIT contextMenuRequested(selectedTrackIds(), more->mapToGlobal(QPoint(0, more->height())));
    });
    const auto menu = [this](QWidget* source, const QPoint& pos) {
        Q_EMIT contextMenuRequested(selectedTrackIds(), source->mapToGlobal(pos));
    };
    setContextMenuPolicy(Qt::CustomContextMenu);
    m_tracks->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(this, &QWidget::customContextMenuRequested, this,
            [this, menu](const QPoint& pos) { menu(this, pos); });
    connect(m_tracks, &QWidget::customContextMenuRequested, this, [this, menu](const QPoint& pos) {
        if (auto* item = m_tracks->itemAt(pos); item && !item->isSelected()) {
            m_tracks->setCurrentItem(item, QItemSelectionModel::ClearAndSelect);
        }
        menu(m_tracks->viewport(), pos);
    });
    connect(m_tracks, &QListWidget::itemSelectionChanged, this, &AlbumDetailWidget::selectionChanged);
    connect(m_tracks, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) {
        Q_EMIT playRequested(m_ids, m_tracks->row(item), false);
    });
    if (m_cache) {
        connect(m_cache, &CoverCache::coverReady, this, [this](bool library, quint64 id) {
            if (m_request.library == library && m_request.trackId == id) updateCover();
        });
    }
    updateColors();
}

void AlbumDetailWidget::setCoverSize(int size) {
    m_coverSize = size;
    m_cover->setFixedSize(size, size);
    updateCover();
    updateGeometry();
}

void AlbumDetailWidget::setAlbum(const AlbumGroup& album, const IpodSnapshot& snapshot, bool library) {
    QHash<quint64, int> positions;
    for (qsizetype i = 0; i < album.trackIds.size(); ++i)
        positions.insert(album.trackIds.at(i), i);

    QList<const Track*> tracks(album.trackIds.size(), nullptr);
    m_request = {library, album.artworkTrackId, {}, 0};
    bool compilation = album.artist.compare(QStringLiteral("Various Artists"), Qt::CaseInsensitive) == 0;
    qint64 duration = 0;
    QString genre;
    for (const Track& track : snapshot.tracks) {
        const auto position = positions.constFind(track.id);
        if (position == positions.cend()) continue;
        tracks[*position] = &track;
        if (track.id == m_request.trackId) {
            m_request.path = track.localPath;
            m_request.modifiedMs = track.sourceModifiedMs;
        }
        compilation |= track.compilation;
        duration += track.lengthMs;
    }
    for (const Track* track : tracks) {
        if (track && !track->genre.isEmpty()) {
            genre = track->genre;
            break;
        }
    }

    m_ids = album.trackIds;
    m_library = library;
    m_mountPoint = snapshot.device.mountPoint;
    m_tracks->clear();
    for (const Track* track : tracks) {
        auto* item = new QListWidgetItem(track ? track->title : QString(), m_tracks);
        if (!track) continue;
        if (track->trackNumber > 0) item->setData(NumberRole, track->trackNumber);
        item->setData(DurationRole, TrackTableModel::formatLength(track->lengthMs));
        if (compilation) item->setData(ArtistRole, track->artist);
    }
    m_title->setText(album.album);
    m_artist->setText(album.artist);
    m_artist->setVisible(!album.artist.isEmpty());
    m_twoLineTracks = !m_compactTracks && compilation;
    QStringList meta;
    const int genreIndex = meta.size();
    auto genres = genre.split(u';', Qt::SkipEmptyParts);
    for (auto& entry : genres) entry = entry.trimmed();
    genres.removeAll(QString());
    if (!genres.isEmpty()) meta.append(genres.constFirst());
    if (album.year > 0) meta.append(QString::number(album.year));
    const auto count = m_ids.size();
    meta.append((count == 1 ? tr("1 song") : tr("%1 songs").arg(count))
                + tr(", %1 min").arg((duration + 30000) / 60000));
    const auto separator = QStringLiteral(" · ");
    auto fullMeta = meta;
    if (genres.size() > 1) {
        fullMeta[genreIndex] = genres.join(QStringLiteral("; "));
        meta[genreIndex] = tr("%1 +%2").arg(genres.constFirst()).arg(genres.size() - 1);
    }
    m_meta->setMetadata(meta.join(separator), fullMeta.join(separator));
    m_findArtwork->setVisible(library && album.missingArtwork());
    setCanAddToDevice(m_canAdd);
    setOnDeviceTrackIds(m_onDeviceIds);
    updateTrackLayout(width());
    updateCover();
}

QList<quint64> AlbumDetailWidget::selectedTrackIds() const {
    auto items = m_tracks->selectionModel()->selectedIndexes();
    if (items.isEmpty()) return m_ids;
    std::sort(items.begin(), items.end(), [](const QModelIndex& a, const QModelIndex& b) {
        return a.row() < b.row();
    });
    QList<quint64> ids;
    for (const QModelIndex& item : items) ids.append(m_ids.at(item.row()));
    return ids;
}

void AlbumDetailWidget::setCanAddToDevice(bool enabled) {
    m_canAdd = enabled;
    m_add->setVisible(m_library && enabled);
    updateGeometry();
}

void AlbumDetailWidget::setOnDeviceTrackIds(QSet<quint64> ids) {
    m_onDeviceIds = std::move(ids);
    m_badge->setVisible(m_library && !m_ids.isEmpty() &&
        std::all_of(m_ids.cbegin(), m_ids.cend(), [this](quint64 id) { return m_onDeviceIds.contains(id); }));
    updateGeometry();
}

QColor AlbumDetailWidget::panelColor() const {
    // A quiet raised surface in the user's light or dark theme: the page
    // (base) colour with a little of the text colour mixed in.
    const QColor window = palette().color(QPalette::Base);
    const QColor text = palette().color(QPalette::Text);
    const qreal mix = window.lightness() < 128 ? 0.08 : 0.055;
    return QColor::fromRgbF(window.redF() + (text.redF() - window.redF()) * mix,
                            window.greenF() + (text.greenF() - window.greenF()) * mix,
                            window.blueF() + (text.blueF() - window.blueF()) * mix);
}

void AlbumDetailWidget::updateCover() {
    QPixmap pixmap;
    if (m_cache && m_request.trackId) pixmap = m_cache->cover(m_request, m_coverSize);
    const qreal dpr = devicePixelRatioF();
    QPixmap image(QSize(m_coverSize, m_coverSize) * dpr);
    image.setDevicePixelRatio(dpr);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    QPainterPath path;
    path.addRoundedRect(QRectF(0, 0, m_coverSize, m_coverSize), 6, 6);
    painter.setClipPath(path);
    painter.fillPath(path, palette().base());
    if (pixmap.isNull()) {
        QFont note = font();
        note.setPixelSize(50);
        painter.setFont(note);
        painter.setPen(palette().color(QPalette::Mid));
        painter.drawText(QRect(0, 0, m_coverSize, m_coverSize), Qt::AlignCenter, QStringLiteral("♫"));
    } else {
        const QSizeF size = pixmap.deviceIndependentSize();
        painter.drawPixmap(QPointF((m_coverSize - size.width()) / 2, (m_coverSize - size.height()) / 2), pixmap);
    }
    painter.end();
    m_cover->setPixmap(image);
    updateColors();
}

void AlbumDetailWidget::updateColors() {
    const QColor text = palette().color(QPalette::WindowText);
    for (auto* label : {m_title, static_cast<QLabel*>(m_meta), m_badge}) {
        QPalette colors = palette();
        colors.setColor(QPalette::WindowText, text);
        label->setPalette(colors);
    }
    QPalette trackColors = palette();
    trackColors.setColor(QPalette::Text, text);
    m_tracks->setPalette(trackColors);
    QColor pill = text;
    pill.setAlpha(36);
    const auto cssColor = [](const QColor& color) {
        return QStringLiteral("rgba(%1,%2,%3,%4)").arg(color.red()).arg(color.green()).arg(color.blue()).arg(color.alpha());
    };
    setStyleSheet(QStringLiteral(
        "QPushButton, QLabel#onDeviceBadge { border: 1px solid transparent; border-radius: 12px; "
        "padding: 3px 8px; color: %1; background-color: %2; } "
        "QPushButton:hover, QPushButton:focus { border-color: %1; } "
        "QPushButton#playAlbum { color: %3; background-color: %4; font-weight: bold; } "
        "QPushButton#findAlbumArtwork { background: transparent; text-decoration: underline; } "
        "QLabel#albumArtist { color: %4; }")
        .arg(cssColor(text), cssColor(pill), cssColor(palette().color(QPalette::HighlightedText)),
             cssColor(palette().color(QPalette::Highlight))));
    update();
}

int AlbumDetailWidget::trackRowHeight() const {
    const int line = fontMetrics().height();
    return m_twoLineTracks ? 2 * line + 8 : qMax(28, line + 12);
}

int AlbumDetailWidget::heightForWidth(int width) const {
    const int columns = width >= twoColumnWidth ? 2 : 1;
    const int rows = (m_tracks->count() + columns - 1) / columns;
    const int rowHeight = trackRowHeight();
    const bool stacked = width < 500;
    const int headerWidth = qMax(1, width - 2 * padding - (stacked ? 0 : m_coverSize + padding));
    // Ask the layout itself, so wrapped titles and the artist line count exactly.
    const int infoHeight = m_info->hasHeightForWidth() ? m_info->heightForWidth(headerWidth)
                                                       : m_info->sizeHint().height();
    const int header = stacked ? m_coverSize + padding + infoHeight : qMax(m_coverSize, infoHeight);
    return header + 3 * padding + rows * rowHeight;
}

void AlbumDetailWidget::updateTrackLayout(int width) {
    const int columns = width >= twoColumnWidth ? 2 : 1;
    const int rows = (m_tracks->count() + columns - 1) / columns;
    const int rowHeight = trackRowHeight();
    const QSize grid(qMax(1, (width - 2 * padding) / columns), rowHeight);
    m_tracks->setGridSize(grid);
    for (int row = 0; row < m_tracks->count(); ++row)
        m_tracks->item(row)->setSizeHint(grid - QSize(1, 1));
    m_tracks->setFixedHeight(rows * rowHeight + 1);
    updateGeometry();
}

void AlbumDetailWidget::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    const int width = event->size().width();
    m_header->setDirection(width < 500 ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    const bool wrapButtons = width < 340;
    if (m_buttonsWrapped != wrapButtons) {
        m_buttonsWrapped = wrapButtons;
        auto* more = findChild<QPushButton*>(QStringLiteral("albumMore"));
        m_buttons->removeWidget(m_add);
        m_buttons->removeWidget(more);
        m_buttons->addWidget(m_add, wrapButtons ? 1 : 0, wrapButtons ? 0 : 2);
        m_buttons->addWidget(more, wrapButtons ? 1 : 0, wrapButtons ? 1 : 3);
    }
    updateTrackLayout(width);
}

void AlbumDetailWidget::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(panelColor());
    painter.drawRoundedRect(rect(), 8, 8);
}

void AlbumDetailWidget::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange) updateCover();

    if (event->type() == QEvent::FontChange) updateTrackLayout(width());
}

}  // namespace mampod
