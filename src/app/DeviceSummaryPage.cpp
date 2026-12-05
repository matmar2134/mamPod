#include "app/DeviceSummaryPage.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QLocale>
#include <QSignalBlocker>
#include <QScrollArea>
#include <QToolButton>
#include <QVBoxLayout>
#include <itdb.h>

#include <algorithm>

namespace mampod {
namespace {

QVBoxLayout* card(QVBoxLayout* layout, const QString& title) {
    auto* frame = new QWidget;
    frame->setObjectName(QStringLiteral("summaryCard"));
    frame->setStyleSheet(QStringLiteral("#summaryCard { background: palette(alternate-base); "
                                        "border: 1px solid palette(mid); border-radius: 10px; }"));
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
        facts->addRow(field, value);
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
    bitrateForm->addRow(tr("AAC bitrate"), m_bitrate);
    options->addLayout(bitrateForm);
    m_soundCheck = new QCheckBox(tr("Send Sound Check values for all iPods"));
    options->addWidget(m_soundCheck);
    options->addWidget(actionButton(settings, contents), 0, Qt::AlignLeft);

    const auto addActions = [contents, layout](const QString& title, const QList<QAction*>& actions) {
        auto* group = card(layout, title);
        for (QAction* action : actions)
            group->addWidget(actionButton(action, contents), 0, Qt::AlignLeft);
    };
    addActions(tr("Backups"), backups);
    addActions(tr("Maintenance"), maintenance);
    layout->addStretch();

    auto* footer = new QVBoxLayout;
    footer->setContentsMargins(24, 0, 24, 16);
    pageLayout->addLayout(footer);
    auto* bottom = card(footer, tr("Storage"));
    m_capacity = new QWidget;
    auto* segments = new QHBoxLayout(m_capacity);
    segments->setContentsMargins(0, 0, 0, 0);
    segments->setSpacing(0);
    m_capacity->setFixedHeight(10);
    m_audio = new QWidget;
    m_other = new QWidget;
    m_free = new QWidget;
    m_audio->setStyleSheet(QStringLiteral("background: palette(highlight);"));
    m_other->setStyleSheet(QStringLiteral("background: palette(mid);"));
    m_free->setStyleSheet(QStringLiteral("background: palette(base);"));
    for (QWidget* segment : {m_audio, m_other, m_free}) segments->addWidget(segment);
    bottom->addWidget(m_capacity);
    m_capacityText = new QLabel;
    m_capacityText->setWordWrap(true);
    bottom->addWidget(m_capacityText);
    auto* buttons = new QHBoxLayout;
    buttons->addStretch();
    buttons->addWidget(actionButton(sync, contents));
    buttons->addWidget(actionButton(eject, contents));
    bottom->addLayout(buttons);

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
    if (!measured) {
        m_capacityText->setText(tr("Storage usage unavailable"));
        return;
    }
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
    auto* segments = qobject_cast<QHBoxLayout*>(m_capacity->layout());
    const qint64 sizes[] = {audio, other, free};
    for (int index = 0; index < 3; ++index) {
        segments->itemAt(index)->widget()->setVisible(sizes[index] > 0);
        segments->setStretch(index, std::max(1, qRound(1000.0 * sizes[index] / info.totalBytes)));
    }
    m_capacityText->setText(tr("Audio %1  ·  Other %2  ·  %3 Free").arg(size(audio), size(other), size(free)));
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
