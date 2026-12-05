#include "app/DeviceSummaryPage.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QSignalBlocker>
#include <QScrollArea>
#include <QToolButton>
#include <QVBoxLayout>
#include <itdb.h>

#include <algorithm>

namespace mampod {
namespace {

class CardSurface : public QWidget {
protected:
    void paintEvent(QPaintEvent*) override {
        const auto base = palette().color(QPalette::Window);
        const auto text = palette().color(QPalette::WindowText);
        const auto blend = [](int base, int text) { return qRound(0.95 * base + 0.05 * text); };
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(palette().color(QPalette::Mid));
        painter.setBrush(QColor(blend(base.red(), text.red()), blend(base.green(), text.green()),
                                blend(base.blue(), text.blue())));
        painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
    }
};

class FlowLayout : public QLayout {
public:
    explicit FlowLayout(int spacing) {
        setContentsMargins(0, 0, 0, 0);
        setSpacing(spacing);
    }
    ~FlowLayout() override { while (auto* item = takeAt(0)) delete item; }

    void addItem(QLayoutItem* item) override { m_items.append(item); }
    int count() const override { return m_items.size(); }
    QLayoutItem* itemAt(int index) const override { return m_items.value(index); }
    QLayoutItem* takeAt(int index) override {
        return index >= 0 && index < count() ? m_items.takeAt(index) : nullptr;
    }
    QSize minimumSize() const override {
        QSize size(0, 0);
        for (auto* item : m_items) size = size.expandedTo(item->minimumSize());
        return size;
    }
    QSize sizeHint() const override { return minimumSize(); }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override { return arrange(QRect(0, 0, width, 0), false); }
    void setGeometry(const QRect& rect) override {
        QLayout::setGeometry(rect);
        arrange(rect, true);
    }

private:
    int arrange(const QRect& rect, bool place) const {
        int x = 0;
        int y = 0;
        int rowHeight = 0;
        for (auto* item : m_items) {
            if (item->isEmpty()) continue;
            const auto size = item->sizeHint();
            if (x > 0 && x + size.width() > rect.width()) {
                x = 0;
                y += rowHeight + spacing();
                rowHeight = 0;
            }
            if (place) item->setGeometry(QRect(rect.topLeft() + QPoint(x, y), size));
            x += size.width() + spacing();
            rowHeight = qMax(rowHeight, size.height());
        }
        return y + rowHeight;
    }

    QList<QLayoutItem*> m_items;
};

QColor storageColor(const QPalette& palette, int segment) {
    if (segment == 0) return QColor(QStringLiteral("#4385cc"));
    if (segment == 1) return QColor(QStringLiteral("#c2813c"));
    // Free space: a faint wash of the text colour, visible on any card background.
    QColor free = palette.color(QPalette::Text);
    free.setAlphaF(0.16);
    return free;
}

class StorageSwatch : public QWidget {
public:
    explicit StorageSwatch(int segment) : m_segment(segment) { setFixedSize(9, 9); }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(storageColor(palette(), m_segment));
        painter.drawRoundedRect(rect(), 2, 2);
    }
private:
    const int m_segment;
};

QVBoxLayout* card(QVBoxLayout* layout, const QString& title) {
    auto* frame = new CardSurface;
    frame->setObjectName(QStringLiteral("summaryCard"));
    auto* contents = new QVBoxLayout(frame);
    contents->setContentsMargins(16, 12, 16, 12);
    auto* heading = new QLabel(title, frame);
    QFont font = heading->font();
    font.setBold(true);
    heading->setFont(font);
    contents->addWidget(heading);
    layout->addWidget(frame);
    return contents;
}

QToolButton* actionButton(QAction* action, QWidget* parent) {
    auto* button = new QToolButton(parent);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    button->setDefaultAction(action);
    return button;
}

}  // namespace

class DeviceSummaryPage::StorageBar : public QWidget {
public:
    StorageBar() { setFixedHeight(10); }

    void setSizes(qint64 audio, qint64 other, qint64 total) {
        m_audio = audio;
        m_other = other;
        m_total = total;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        if (m_total <= 0 || width() <= 0) return;
        const int otherWidth = m_other > 0
            ? qBound(qMin(2, width()), qRound(width() * (double(m_other) / m_total)), width()) : 0;
        const qint64 remaining = m_total - m_other;
        const int audioWidth = remaining > 0 ? qRound((width() - otherWidth) * (double(m_audio) / remaining)) : 0;
        const int freeWidth = width() - audioWidth - otherWidth;

        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        QPainterPath shape;
        shape.addRoundedRect(rect(), 5, 5);
        painter.setClipPath(shape);
        int x = 0;
        int segment = 0;
        for (int length : {audioWidth, otherWidth, freeWidth}) {
            painter.fillRect(x, 0, length, height(), storageColor(palette(), segment++));
            x += length;
        }
    }

private:
    qint64 m_audio = 0;
    qint64 m_other = 0;
    qint64 m_total = 0;
};

DeviceSummaryPage::DeviceSummaryPage(QAction* sync, QAction* settings, QAction* eject,
                                     const QList<QAction*>& backups, const QList<QAction*>& maintenance,
                                     QWidget* parent)
    : QWidget(parent) {
    setObjectName(QStringLiteral("deviceSummaryPage"));
    auto* pageLayout = new QVBoxLayout(this);
    pageLayout->setContentsMargins(0, 0, 0, 0);
    auto* scroll = new QScrollArea(this);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    pageLayout->addWidget(scroll, 1);
    auto* contents = new QWidget;
    auto* layout = new QVBoxLayout(contents);
    layout->setContentsMargins(24, 20, 24, 20);
    layout->setSpacing(12);
    scroll->setWidget(contents);

    m_name = new QLabel;
    auto font = m_name->font();
    font.setPointSizeF(font.pointSizeF() * 1.65);
    font.setBold(true);
    m_name->setFont(font);
    m_name->setWordWrap(true);
    m_name->setTextFormat(Qt::PlainText);
    layout->addWidget(m_name);
    m_model = new QLabel;
    m_model->setWordWrap(true);
    m_model->setTextFormat(Qt::PlainText);
    layout->addWidget(m_model);

    auto* facts = new QFormLayout;
    facts->setRowWrapPolicy(QFormLayout::WrapLongRows);
    card(layout, tr("Device details"))->addLayout(facts);
    for (const auto& field : {tr("Capacity"), tr("Serial Number"), tr("Format"), tr("Software Version"), tr("Songs")}) {
        auto* value = new QLabel;
        value->setWordWrap(true);
        value->setTextFormat(Qt::PlainText);
        value->setTextInteractionFlags(Qt::TextSelectableByMouse);
        m_facts.append(value);
        auto* label = new QLabel(field);
        label->setForegroundRole(QPalette::PlaceholderText);
        facts->addRow(label, value);
    }

    auto* options = card(layout, tr("Sync and transfer options"));
    m_syncMode = new QLabel;
    m_syncMode->setWordWrap(true);
    options->addWidget(m_syncMode);
    m_conversion = new QCheckBox(tr("Convert lossless songs to AAC"));
    options->addWidget(m_conversion);
    m_bitrate = new QComboBox;
    for (const int bitrate : {128, 192, 256, 320})
        m_bitrate->addItem(tr("%1 kbps").arg(bitrate), bitrate);
    auto* bitrateForm = new QFormLayout;
    bitrateForm->setFieldGrowthPolicy(QFormLayout::FieldsStayAtSizeHint);
    bitrateForm->setRowWrapPolicy(QFormLayout::WrapLongRows);
    bitrateForm->addRow(tr("AAC bitrate"), m_bitrate);
    options->addLayout(bitrateForm);
    m_soundCheck = new QCheckBox(tr("Send Sound Check values"));
    options->addWidget(m_soundCheck);
    auto* soundCheckNote = new QLabel(tr("Applies to all iPods"));
    soundCheckNote->setForegroundRole(QPalette::PlaceholderText);
    soundCheckNote->setWordWrap(true);
    options->addWidget(soundCheckNote);
    options->addWidget(actionButton(settings, contents), 0, Qt::AlignLeft);

    const auto addActions = [contents, layout](const QString& title, const QList<QAction*>& actions) {
        auto* group = card(layout, title);
        auto* buttons = new FlowLayout(6);
        group->addLayout(buttons);
        for (QAction* action : actions) buttons->addWidget(actionButton(action, contents));
    };
    addActions(tr("Backups"), backups);
    addActions(tr("Maintenance"), maintenance);
    auto* bottom = card(layout, tr("Storage"));
    m_capacity = new StorageBar;
    bottom->addWidget(m_capacity);
    m_legend = new QWidget;
    auto* legend = new FlowLayout(12);
    m_legend->setLayout(legend);
    for (int segment = 0; segment < 3; ++segment) {
        auto* item = new QWidget;
        auto* row = new QHBoxLayout(item);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(5);
        row->addWidget(new StorageSwatch(segment));
        auto* label = new QLabel;
        row->addWidget(label);
        m_storageLabels.append(label);
        legend->addWidget(item);
    }
    bottom->addWidget(m_legend);
    m_capacityText = new QLabel(tr("Storage usage unavailable"));
    m_capacityText->setWordWrap(true);
    bottom->addWidget(m_capacityText);
    auto* buttons = new FlowLayout(6);
    bottom->addLayout(buttons);
    buttons->addWidget(actionButton(sync, contents));
    buttons->addWidget(actionButton(eject, contents));
    layout->addStretch();

    connect(m_conversion, &QCheckBox::toggled, this, [this](bool checked) {
        m_bitrate->setEnabled(checked && m_conversion->isEnabled());
        Q_EMIT conversionChanged(checked, m_bitrate->currentData().toInt());
    });
    connect(m_bitrate, &QComboBox::currentIndexChanged, this, [this] {
        Q_EMIT conversionChanged(m_conversion->isChecked(), m_bitrate->currentData().toInt());
    });
    connect(m_soundCheck, &QCheckBox::toggled, this, &DeviceSummaryPage::soundCheckChanged);
    setOptionsAvailable(false);
}

void DeviceSummaryPage::setDevice(const IpodSnapshot& snapshot) {
    const auto& info = snapshot.device;
    const QLocale locale;
    const auto size = [&locale](qint64 bytes) { return locale.formattedDataSize(bytes, 2); };
    const auto detail = [this](const QString& value) { return value.isEmpty() ? tr("Unknown") : value; };
    m_name->setText(info.name.isEmpty() ? tr("iPod") : info.name);
    m_model->setText(QStringList({info.generation, info.model, info.modelNumber})
                         .filter(QRegularExpression(QStringLiteral(".+"))).join(QStringLiteral(" · ")));
    m_facts[0]->setText(info.totalBytes > 0 ? size(info.totalBytes)
                        : info.nominalCapacityGb > 0 ? tr("%1 GB").arg(locale.toString(info.nominalCapacityGb))
                                                    : tr("Unknown"));
    m_facts[1]->setText(detail(info.serial));
    QString format = info.isDrive ? info.fileSystem : QString{};
    if (format.compare(QStringLiteral("fat32"), Qt::CaseInsensitive) == 0) format = QStringLiteral("FAT32");
    if (format.compare(QStringLiteral("hfs"), Qt::CaseInsensitive) == 0) format = QStringLiteral("HFS");
    if (format.compare(QStringLiteral("hfsplus"), Qt::CaseInsensitive) == 0) format = QStringLiteral("HFS+");
    m_facts[2]->setText(detail(format));
    m_facts[3]->setText(detail(info.firmware));
    m_facts[4]->setText(locale.toString(snapshot.tracks.size()));

    const bool measured = info.isDrive && info.totalBytes > 0;
    m_capacity->setVisible(measured);
    m_legend->setVisible(measured);
    m_capacityText->setVisible(!measured);
    if (!measured) return;
    const qint64 free = std::clamp<qint64>(info.freeBytes, 0, info.totalBytes);
    const qint64 used = info.totalBytes - free;
    qint64 audio = 0;
    constexpr quint32 video = ITDB_MEDIATYPE_MOVIE | ITDB_MEDIATYPE_MUSICVIDEO | ITDB_MEDIATYPE_TVSHOW;
    constexpr quint32 documents = ITDB_MEDIATYPE_EPUB_BOOK | ITDB_MEDIATYPE_PDF_BOOK | ITDB_MEDIATYPE_ITUNES_EXTRA;
    for (const Track& track : snapshot.tracks) {
        if ((track.mediaType & (video | documents)) == 0)
            audio += std::clamp<qint64>(track.sizeBytes, 0, used - audio);
    }
    const qint64 other = used - audio;
    m_capacity->setSizes(audio, other, info.totalBytes);
    m_storageLabels[0]->setText(tr("Audio %1").arg(size(audio)));
    m_storageLabels[1]->setText(tr("Other %1").arg(size(other)));
    m_storageLabels[2]->setText(tr("Free %1").arg(size(free)));
}

void DeviceSummaryPage::setOptions(const SyncSettings& settings) {
    const QSignalBlocker conversionBlock(m_conversion);
    const QSignalBlocker bitrateBlock(m_bitrate);
    m_settingsLoaded = true;
    m_conversion->setChecked(settings.convertLosslessToAac);
    const int bitrate = m_bitrate->findData(settings.losslessAacBitrateKbps);
    m_bitrate->setCurrentIndex(bitrate >= 0 ? bitrate : m_bitrate->findData(256));
    switch (settings.mode) {
    case SyncMode::Manual: m_syncMode->setText(tr("Manual sync")); break;
    case SyncMode::Everything: m_syncMode->setText(tr("Sync the entire library")); break;
    case SyncMode::Selected: {
        QStringList counts;
        if (const auto n = settings.playlists.size(); n > 0)
            counts.append(n == 1 ? tr("1 playlist") : tr("%1 playlists").arg(n));
        if (const auto n = settings.artists.size(); n > 0)
            counts.append(n == 1 ? tr("1 artist") : tr("%1 artists").arg(n));
        if (const auto n = settings.albums.size(); n > 0)
            counts.append(n == 1 ? tr("1 album") : tr("%1 albums").arg(n));
        if (const auto n = settings.genres.size(); n > 0)
            counts.append(n == 1 ? tr("1 genre") : tr("%1 genres").arg(n));
        m_syncMode->setText(counts.isEmpty() ? tr("Sync selected music")
            : tr("Sync selected music · %1").arg(QLocale().createSeparatedList(counts)));
        break;
    }
    }
}

void DeviceSummaryPage::clearOptions() {
    const QSignalBlocker conversionBlock(m_conversion);
    const QSignalBlocker bitrateBlock(m_bitrate);
    m_settingsLoaded = false;
    m_conversion->setChecked(false);
    m_bitrate->setCurrentIndex(m_bitrate->findData(256));
    setOptionsAvailable(false);
}

void DeviceSummaryPage::setOptionsAvailable(bool available) {
    if (!available && !m_settingsLoaded) m_syncMode->setText(tr("Sync settings unavailable"));
    m_conversion->setEnabled(available && m_settingsLoaded);
    m_bitrate->setEnabled(m_conversion->isEnabled() && m_conversion->isChecked());
}

void DeviceSummaryPage::setSoundCheck(bool enabled) {
    const QSignalBlocker block(m_soundCheck);
    m_soundCheck->setChecked(enabled);
}

}  // namespace mampod
