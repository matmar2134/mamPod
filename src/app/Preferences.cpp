#include "app/Preferences.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QSettings>
#include <QStyle>
#include <QStyleHints>
#include <QVBoxLayout>

namespace mampod {

QList<QPair<QString, QColor>> Preferences::accentChoices() {
    return {
        {QObject::tr("System default"), QColor()},
        {QObject::tr("Blue"), QColor(0x2f, 0x7c, 0xf6)},
        {QObject::tr("Teal"), QColor(0x14, 0xa3, 0x9a)},
        {QObject::tr("Green"), QColor(0x3d, 0xa3, 0x4b)},
        {QObject::tr("Orange"), QColor(0xe8, 0x82, 0x1e)},
        {QObject::tr("Red"), QColor(0xe0, 0x45, 0x45)},
        {QObject::tr("Pink"), QColor(0xd9, 0x4f, 0x9a)},
        {QObject::tr("Purple"), QColor(0x8e, 0x5b, 0xd9)},
    };
}

Preferences Preferences::load() {
    QSettings s;
    Preferences p;
    p.theme = static_cast<ThemeMode>(s.value(QStringLiteral("ui/theme"), 0).toInt());
    p.accent = s.value(QStringLiteral("ui/accent")).toString();
    p.addOptions.losslessTarget =
        static_cast<LosslessTarget>(s.value(QStringLiteral("add/losslessTarget"), 0).toInt());
    p.addOptions.aacBitrateKbps = s.value(QStringLiteral("add/aacBitrate"), 256).toInt();
    p.addOptions.skipDuplicates = s.value(QStringLiteral("add/skipDuplicates"), true).toBool();
    return p;
}

void Preferences::save() const {
    QSettings s;
    s.setValue(QStringLiteral("ui/theme"), static_cast<int>(theme));
    s.setValue(QStringLiteral("ui/accent"), accent);
    s.setValue(QStringLiteral("add/losslessTarget"), static_cast<int>(addOptions.losslessTarget));
    s.setValue(QStringLiteral("add/aacBitrate"), addOptions.aacBitrateKbps);
    s.setValue(QStringLiteral("add/skipDuplicates"), addOptions.skipDuplicates);
}

void Preferences::applyTheme() const {
    QStyleHints* hints = QGuiApplication::styleHints();
    switch (theme) {
        case ThemeMode::System: hints->unsetColorScheme(); break;
        case ThemeMode::Light: hints->setColorScheme(Qt::ColorScheme::Light); break;
        case ThemeMode::Dark: hints->setColorScheme(Qt::ColorScheme::Dark); break;
    }
    // Only the accent roles are set; every other role keeps resolving from the
    // platform theme, so light/dark switching still works.
    QPalette palette;
    const QColor color(accent);
    if (color.isValid()) {
        palette.setColor(QPalette::Highlight, color);
        palette.setColor(QPalette::Accent, color);
        palette.setColor(QPalette::HighlightedText, color.lightness() > 160 ? Qt::black : Qt::white);
        palette.setColor(QPalette::Link, color);
    }
    QApplication::setPalette(palette);
}

PreferencesDialog::PreferencesDialog(QWidget* parent)
    : QDialog(parent),
      m_theme(new QComboBox(this)),
      m_accent(new QComboBox(this)),
      m_lossless(new QComboBox(this)),
      m_bitrate(new QComboBox(this)),
      m_skipDuplicates(new QCheckBox(tr("Skip songs that are already on the iPod"), this)) {
    setWindowTitle(tr("Preferences"));
    const Preferences p = Preferences::load();

    m_theme->addItems({tr("Match system"), tr("Light"), tr("Dark")});
    m_theme->setCurrentIndex(static_cast<int>(p.theme));

    for (const auto& [name, color] : Preferences::accentChoices()) {
        QPixmap swatch(14, 14);
        swatch.fill(Qt::transparent);
        if (color.isValid()) {
            QPainter painter(&swatch);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setBrush(color);
            painter.setPen(Qt::NoPen);
            painter.drawEllipse(swatch.rect().adjusted(1, 1, -1, -1));
        }
        m_accent->addItem(QIcon(swatch), name, color.isValid() ? color.name() : QString());
    }
    m_accent->setCurrentIndex(std::max(0, m_accent->findData(p.accent)));

    m_lossless->addItem(tr("Apple Lossless (ALAC) — best quality, larger"), static_cast<int>(LosslessTarget::Alac));
    m_lossless->addItem(tr("AAC — smaller files"), static_cast<int>(LosslessTarget::Aac));
    m_lossless->setCurrentIndex(static_cast<int>(p.addOptions.losslessTarget));
    for (int kbps : {128, 192, 256, 320}) m_bitrate->addItem(tr("%1 kbps").arg(kbps), kbps);
    m_bitrate->setCurrentIndex(std::max(0, m_bitrate->findData(p.addOptions.aacBitrateKbps)));
    m_skipDuplicates->setChecked(p.addOptions.skipDuplicates);

    auto* look = new QGroupBox(tr("Appearance"), this);
    auto* lookForm = new QFormLayout(look);
    lookForm->addRow(tr("Theme"), m_theme);
    lookForm->addRow(tr("Accent color"), m_accent);

    auto* adding = new QGroupBox(tr("Adding songs"), this);
    auto* addForm = new QFormLayout(adding);
    auto* note = new QLabel(tr("FLAC, Ogg, Opus, WMA and other formats the iPod cannot play are converted "
                               "automatically. MP3, AAC and Apple Lossless files are copied as they are."),
                            adding);
    note->setWordWrap(true);
    note->setForegroundRole(QPalette::PlaceholderText);
    addForm->addRow(note);
    addForm->addRow(tr("Convert lossless to"), m_lossless);
    addForm->addRow(tr("AAC quality"), m_bitrate);
    addForm->addRow(QString(), m_skipDuplicates);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(look);
    layout->addWidget(adding);
    layout->addWidget(buttons);

    // Live preview of the theme.
    auto preview = [this] { preferences().applyTheme(); };
    connect(m_theme, &QComboBox::currentIndexChanged, this, preview);
    connect(m_accent, &QComboBox::currentIndexChanged, this, preview);
    connect(this, &QDialog::rejected, this, [] { Preferences::load().applyTheme(); });
}

Preferences PreferencesDialog::preferences() const {
    Preferences p;
    p.theme = static_cast<ThemeMode>(m_theme->currentIndex());
    p.accent = m_accent->currentData().toString();
    p.addOptions.losslessTarget = static_cast<LosslessTarget>(m_lossless->currentData().toInt());
    p.addOptions.aacBitrateKbps = m_bitrate->currentData().toInt();
    p.addOptions.skipDuplicates = m_skipDuplicates->isChecked();
    return p;
}

}  // namespace mampod
