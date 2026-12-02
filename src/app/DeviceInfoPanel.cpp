#include "app/DeviceInfoPanel.h"

#include <QDir>
#include <QLabel>
#include <QLocale>
#include <QProgressBar>
#include <QToolButton>
#include <QVBoxLayout>

namespace mampod {

DeviceInfoPanel::DeviceInfoPanel(QWidget* parent)
    : QWidget(parent),
      m_name(new QLabel(this)),
      m_model(new QLabel(this)),
      m_details(new QLabel(this)),
      m_usage(new QProgressBar(this)),
      m_usageText(new QLabel(this)) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(4);

    QFont nameFont = m_name->font();
    nameFont.setPointSizeF(nameFont.pointSizeF() * 1.3);
    nameFont.setBold(true);
    m_name->setFont(nameFont);
    m_name->setWordWrap(true);

    m_model->setWordWrap(true);
    m_details->setWordWrap(true);
    m_details->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_details->setForegroundRole(QPalette::PlaceholderText);
    // Long paths must wrap/clip instead of widening the whole sidebar.
    for (QLabel* label : {m_name, m_model, m_details, m_usageText}) {
        label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    }

    m_usage->setTextVisible(false);
    m_usage->setMaximumHeight(8);
    m_usage->setRange(0, 1000);
    m_usageText->setForegroundRole(QPalette::PlaceholderText);

    layout->addWidget(m_name);
    layout->addWidget(m_model);
    layout->addWidget(m_details);
    layout->addSpacing(4);
    layout->addWidget(m_usage);
    layout->addWidget(m_usageText);
    clear();
}

void DeviceInfoPanel::setDevice(const DeviceInfo& info, int trackCount) {
    const QLocale locale;
    m_name->setText(info.name.isEmpty() ? tr("iPod") : info.name);

    QString model = info.generation;
    if (!model.isEmpty() && info.nominalCapacityGb > 0) model += tr(" · %1 GB model").arg(info.nominalCapacityGb);
    m_model->setText(model.isEmpty() ? tr("Unknown model") : model);

    QStringList details;
    // Storage well beyond the factory capacity means an SD/flash/HDD upgrade.
    const double actualGb = double(info.totalBytes) / 1e9;
    if (info.isDrive && info.nominalCapacityGb > 0 && actualGb > info.nominalCapacityGb * 1.15) {
        details << tr("Upgraded storage: %1").arg(locale.formattedDataSize(info.totalBytes, 1));
    }
    if (info.isDrive) {
        details << tr("Drive: %1 (%2)").arg(QDir::toNativeSeparators(info.mountPoint),
                                             info.fileSystem.isEmpty() ? tr("unknown") : info.fileSystem);
    } else {
        details << tr("Copied folder: %1").arg(QDir::toNativeSeparators(info.mountPoint));
    }
    if (!info.modelNumber.isEmpty()) {
        details << (info.model.isEmpty() || info.model == QLatin1String("Invalid")
                        ? tr("Model number: %1").arg(info.modelNumber)
                        : tr("Model: %1, %2").arg(info.model, info.modelNumber));
    }
    details << tr("Firmware: %1").arg(info.firmware.isEmpty() ? tr("unknown") : info.firmware);
    if (!info.serial.isEmpty()) details << tr("Serial: %1").arg(info.serial);
    details << tr("Songs: %1").arg(locale.toString(trackCount));
    m_details->setText(details.join(u'\n'));

    if (info.isDrive && info.totalBytes > 0) {
        const qint64 used = info.totalBytes - info.freeBytes;
        m_usage->setValue(static_cast<int>(1000.0 * double(used) / double(info.totalBytes)));
        m_usageText->setText(tr("%1 free of %2")
                                 .arg(locale.formattedDataSize(info.freeBytes, 1),
                                      locale.formattedDataSize(info.totalBytes, 1)));
        m_usage->show();
        m_usageText->show();
    } else {
        m_usage->hide();
        m_usageText->hide();
    }
}

void DeviceInfoPanel::clear() {
    m_name->setText(tr("No iPod"));
    m_model->clear();
    m_details->clear();
    m_usage->hide();
    m_usageText->hide();
}

void DeviceInfoPanel::addSyncSettingsAction(QAction* action) {
    auto* button = new QToolButton(this);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    button->setDefaultAction(action);
    layout()->addWidget(button);
}

}  // namespace mampod
