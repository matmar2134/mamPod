#include "app/Preferences.h"

#include "app/Theme.h"
#include "media/ConversionCache.h"
#include "media/CpuInfo.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QPushButton>
#include <QSpinBox>
#include <QTabBar>
#include <QTabWidget>

#include <algorithm>
#include <QSettings>
#include <QStyle>
#include <QStyleHints>
#include <QVBoxLayout>

namespace mampod {
namespace {

constexpr qint64 kGigabyte = 1024LL * 1024 * 1024;
constexpr qint64 kDefaultCacheBytes = 5 * kGigabyte;

}  // namespace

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
    p.addOptions.setSoundCheck = s.value(QStringLiteral("add/setSoundCheck"), true).toBool();
    p.addOptions.skipDuplicates = s.value(QStringLiteral("add/skipDuplicates"), true).toBool();
    p.addOptions.conversionCacheBytes =
        s.value(QStringLiteral("add/conversionCacheBytes"), kDefaultCacheBytes).toLongLong();
    p.addOptions.processingThreads = std::clamp(s.value(QStringLiteral("add/conversionThreads"), 0).toInt(), 0,
                                                CpuInfo::detect().threads);
    p.checkForUpdatesAutomatically = s.value(QStringLiteral("updates/automatic"), true).toBool();
    p.organizeLibrary = s.value(QStringLiteral("library/organize"), false).toBool();
    return p;
}

void Preferences::save() const {
    QSettings s;
    s.setValue(QStringLiteral("ui/theme"), static_cast<int>(theme));
    s.setValue(QStringLiteral("ui/accent"), accent);
    s.setValue(QStringLiteral("add/losslessTarget"), static_cast<int>(addOptions.losslessTarget));
    s.setValue(QStringLiteral("add/aacBitrate"), addOptions.aacBitrateKbps);
    s.setValue(QStringLiteral("add/setSoundCheck"), addOptions.setSoundCheck);
    s.setValue(QStringLiteral("add/skipDuplicates"), addOptions.skipDuplicates);
    s.setValue(QStringLiteral("add/conversionCacheBytes"), addOptions.conversionCacheBytes);
    s.setValue(QStringLiteral("add/conversionThreads"), addOptions.processingThreads);
    s.setValue(QStringLiteral("updates/automatic"), checkForUpdatesAutomatically);
    s.setValue(QStringLiteral("library/organize"), organizeLibrary);
    // A lower limit takes effect right away.
    ConversionCache::trim(addOptions.conversionCacheBytes);
}

void Preferences::applyTheme() const {
    QStyleHints* hints = QGuiApplication::styleHints();
    static ThemeMode requestedMode = ThemeMode::System;
    static QColor requestedAccent;
    const auto apply = [hints] {
        const bool dark = requestedMode == ThemeMode::Dark ||
                          (requestedMode == ThemeMode::System && hints->colorScheme() == Qt::ColorScheme::Dark);
        const QColor accent = requestedAccent.isValid() ? requestedAccent
            : QApplication::style()->standardPalette().color(QPalette::Accent);
        QApplication::setPalette(Theme::palette(dark, accent));
    };
    static const auto colorSchemeConnection = QObject::connect(hints, &QStyleHints::colorSchemeChanged, qApp, apply);
    requestedMode = theme;
    requestedAccent = QColor(accent);
    switch (theme) {
        case ThemeMode::System: hints->unsetColorScheme(); break;
        case ThemeMode::Light: hints->setColorScheme(Qt::ColorScheme::Light); break;
        case ThemeMode::Dark: hints->setColorScheme(Qt::ColorScheme::Dark); break;
    }
    apply();
}

PreferencesDialog::PreferencesDialog(QWidget* parent)
    : QDialog(parent),
      m_theme(new QComboBox(this)),
      m_accent(new QComboBox(this)),
      m_lossless(new QComboBox(this)),
      m_bitrate(new QComboBox(this)),
      m_cache(new QComboBox(this)),
      m_skipDuplicates(new QCheckBox(tr("Skip songs that are already on the iPod"), this)),
      m_soundCheck(new QCheckBox(tr("Set Sound Check values on the iPod"), this)),
      m_threads(new QSpinBox(this)),
      m_checkForUpdates(new QCheckBox(tr("Check for updates automatically"), this)) {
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

    m_lossless->addItem(tr("Apple Lossless (ALAC)"), static_cast<int>(LosslessTarget::Alac));
    m_lossless->addItem(tr("AAC"), static_cast<int>(LosslessTarget::Aac));
    m_lossless->setCurrentIndex(static_cast<int>(p.addOptions.losslessTarget));
    for (int kbps : {128, 192, 256, 320}) m_bitrate->addItem(tr("%1 kbps").arg(kbps), kbps);
    m_bitrate->setCurrentIndex(std::max(0, m_bitrate->findData(p.addOptions.aacBitrateKbps)));
    m_soundCheck->setChecked(p.addOptions.setSoundCheck);
    m_skipDuplicates->setChecked(p.addOptions.skipDuplicates);
    m_cache->addItem(tr("Off"), qint64(0));
    for (int gb : {2, 5, 10, 25}) m_cache->addItem(tr("Up to %1 GB").arg(gb), qint64(gb) * kGigabyte);
    if (m_cache->findData(p.addOptions.conversionCacheBytes) < 0) {
        m_cache->addItem(QLocale().formattedDataSize(p.addOptions.conversionCacheBytes),
                         p.addOptions.conversionCacheBytes);
    }
    m_cache->setCurrentIndex(m_cache->findData(p.addOptions.conversionCacheBytes));
    // 0 = automatic: one song per physical core.
    const CpuInfo cpu = CpuInfo::detect();
    m_threads->setRange(0, cpu.threads);
    m_threads->setSpecialValueText(tr("Automatic (%1)").arg(CpuInfo::effectiveProcessingThreads(0)));
    m_threads->setSuffix(tr(" at a time"));
    m_threads->setValue(p.addOptions.processingThreads);

    auto* lookCard = Theme::card(*this, tr("Appearance"));
    auto* look = lookCard->parentWidget();
    look->setObjectName(QStringLiteral("appearanceSettings"));
    auto* lookForm = new QFormLayout;
    lookCard->addLayout(lookForm);
    lookForm->addRow(tr("Theme"), m_theme);
    lookForm->addRow(tr("Accent color"), m_accent);

    auto* transferLayout = Theme::card(*this, tr("iPod Transfers"));
    transferLayout->addWidget(m_skipDuplicates);
    transferLayout->addWidget(m_soundCheck);
    m_soundCheck->setToolTip(tr("Send track volume information when adding or syncing songs. "
                               "Turn on Sound Check on your iPod to use it."));

    auto* addingCard = Theme::card(*this, tr("Conversion"));
    auto* adding = addingCard->parentWidget();
    auto* addForm = new QFormLayout;
    addingCard->addLayout(addForm);
    adding->setToolTip(tr("FLAC, Ogg, Opus, WMA and other formats the iPod cannot play are converted "
                          "automatically. Compatible MP3, AAC and Apple Lossless files are copied as they are "
                          "unless the iPod's Sync Settings require conversion."));
    addForm->addRow(tr("Convert lossless audio to"), m_lossless);
    m_lossless->setToolTip(tr("Choose the format for lossless audio that needs conversion. "
                              "You can also choose AAC for all lossless songs in an iPod's Sync Settings."));
    addForm->addRow(tr("AAC bitrate"), m_bitrate);
    m_bitrate->setToolTip(tr("Used whenever mamPod converts a song to AAC."));

    // Converted files: kept so adding a song again (to another iPod, or after
    // deleting it) doesn't convert it again.
    auto* cacheRow = new QHBoxLayout;
    cacheRow->addWidget(m_cache, 1);
    auto* clearCache = new QPushButton(tr("Clear"), adding);
    Theme::button(*clearCache, Theme::Button::Secondary);
    clearCache->setAutoDefault(false);
    clearCache->setToolTip(tr("Delete cached conversions now. Your original songs are kept."));
    cacheRow->addWidget(clearCache);
    addForm->addRow(tr("Keep converted files"), cacheRow);
    auto* cacheNote = new QLabel(adding);
    cacheNote->setWordWrap(true);
    Theme::text(*cacheNote, Theme::Text::Secondary);
    auto showCacheSize = [cacheNote, clearCache] {
        const qint64 used = ConversionCache::sizeBytes();
        cacheNote->setText(tr("Cache in use: %1")
                               .arg(QLocale().formattedDataSize(used)));
        clearCache->setEnabled(used > 0);
    };
    showCacheSize();
    connect(clearCache, &QPushButton::clicked, this, [showCacheSize] {
        ConversionCache::clear();
        showCacheSize();
    });
    addForm->addRow(cacheNote);

    auto* performanceCard = Theme::card(*this, tr("Performance"));
    performanceCard->parentWidget()->setObjectName(QStringLiteral("performanceSettings"));
    auto* performanceForm = new QFormLayout;
    performanceCard->addLayout(performanceForm);
    performanceForm->addRow(tr("Songs processed at once"), m_threads);
    m_threads->setToolTip(tr("Applies to converting songs for the iPod, Analyze Volume, and fingerprinting "
                             "for Identify by Sound. Automatic uses one song per physical processor core "
                             "where available. Lower this setting to leave more resources for other apps."));

    auto* updatesLayout = Theme::card(*this, tr("Updates"));
    m_checkForUpdates->setChecked(p.checkForUpdatesAutomatically);
    m_checkForUpdates->setToolTip(tr("Check GitHub at startup, at most once every 24 hours. "
                                    "You can check manually from the Help menu at any time."));
    updatesLayout->addWidget(m_checkForUpdates);

    for (auto* form : {lookForm, addForm, performanceForm}) {
        Theme::spacing(*form, 0, Theme::smallGap);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    }

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setDefault(true);
    Theme::button(*buttons->button(QDialogButtonBox::Ok), Theme::Button::Primary);
    Theme::button(*buttons->button(QDialogButtonBox::Cancel), Theme::Button::Secondary);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    resize(740, 530);
    auto* layout = Theme::dialogLayout(*this, tr("Preferences"));
    m_tabs = new QTabWidget(this);
    m_tabs->setDocumentMode(true);
    Theme::tabs(*m_tabs->tabBar());
    auto* general = new QWidget(m_tabs);
    auto* generalLayout = new QGridLayout(general);
    Theme::spacing(*generalLayout, 0);
    generalLayout->addWidget(look, 0, 0);
    generalLayout->addWidget(transferLayout->parentWidget(), 0, 1);
    generalLayout->addWidget(adding, 1, 0);
    auto* system = new QVBoxLayout;
    system->setSpacing(Theme::gap);
    system->addWidget(performanceCard->parentWidget());
    system->addWidget(updatesLayout->parentWidget());
    system->addStretch();
    generalLayout->addLayout(system, 1, 1);
    generalLayout->setColumnStretch(0, 1);
    generalLayout->setColumnStretch(1, 1);
    generalLayout->setRowStretch(2, 1);
    m_tabs->addTab(general, tr("General"));

    const BrowseSettings settings;
    const auto options = settings.options();
    auto* browsing = new QWidget(m_tabs);
    auto* browseLayout = new QHBoxLayout(browsing);
    Theme::spacing(*browseLayout, 0);
    auto* viewsLayout = Theme::card(*browsing, tr("Visible Views"));
    auto* views = viewsLayout->parentWidget();
    for (const auto view : libraryBrowseViews) {
        auto* check = new QCheckBox(browseViewName(view), views);
        check->setChecked(options.visible(view));
        check->setEnabled(view != BrowseView::Songs);
        viewsLayout->addWidget(check);
        m_visibleViews.append({view, check});
    }
    browseLayout->addWidget(views, 1, Qt::AlignTop);

    auto* behaviorCard = Theme::card(*browsing, tr("Browsing"));
    auto* behavior = behaviorCard->parentWidget();
    auto* form = new QFormLayout;
    behaviorCard->addLayout(form);
    Theme::spacing(*form, 0, Theme::smallGap);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    const auto combo = [behavior, form](const QString& title, const QStringList& choices, int index) {
        auto* field = new QComboBox(behavior);
        field->addItems(choices);
        field->setCurrentIndex(index);
        form->addRow(title, field);
        return field;
    };
    m_navigation = combo(tr("Navigation"), {tr("Sidebar"), tr("Switcher")}, static_cast<int>(options.navigation));
    m_albumOpen = combo(tr("Open albums"), {tr("Below Row"), tr("Separate Page")}, static_cast<int>(options.albumOpen));
    m_albumSort = combo(tr("Album sort"), {tr("Artist"), tr("Title"), tr("Year"), tr("Recently Added")},
                        static_cast<int>(options.albumSort));
    m_startView = combo(tr("Start view"), {tr("Albums"), tr("Songs"), tr("Last Used")},
                        static_cast<int>(options.startView));
    m_coverSize = new QSpinBox(behavior);
    m_coverSize->setRange(80, 320);
    m_coverSize->setSuffix(tr(" px"));
    m_coverSize->setValue(options.coverSize);
    form->addRow(tr("Cover size"), m_coverSize);
    m_deviceSummary = new QCheckBox(tr("Show Summary when selecting an iPod"), behavior);
    m_deviceSummary->setChecked(options.deviceSummary);
    form->addRow(m_deviceSummary);
    browseLayout->addWidget(behavior, 2, Qt::AlignTop);
    m_tabs->addTab(browsing, tr("Browsing"));
    layout->addWidget(m_tabs);
    layout->addWidget(buttons);

    // Live preview of the theme.
    auto preview = [this] { preferences().applyTheme(); };
    connect(m_theme, &QComboBox::currentIndexChanged, this, preview);
    connect(m_accent, &QComboBox::currentIndexChanged, this, preview);
    connect(this, &QDialog::rejected, this, [] { Preferences::load().applyTheme(); });
}

void PreferencesDialog::addLibraryFolders(QWidget* folders) {
    auto* library = new QWidget(m_tabs);
    auto* layout = new QVBoxLayout(library);
    Theme::spacing(*layout, 0);
    layout->addWidget(folders);
    m_organizeLibrary = new QCheckBox(tr("Keep library folder organized"), library);
    m_organizeLibrary->setChecked(Preferences::load().organizeLibrary);
    m_organizeLibrary->setToolTip(tr("Renames and moves song files on disk into Artist/Album folders after tag edits."));
    layout->addWidget(m_organizeLibrary);
    layout->addStretch();
    m_tabs->addTab(library, tr("Library"));
}

BrowseSettings::Options PreferencesDialog::browseOptions() const {
    BrowseSettings::Options options;
    for (const auto& [view, check] : m_visibleViews) options.setVisible(view, check->isChecked());
    options.navigation = static_cast<BrowseNavigation>(m_navigation->currentIndex());
    options.albumOpen = static_cast<AlbumOpenMode>(m_albumOpen->currentIndex());
    options.albumSort = static_cast<AlbumSort>(m_albumSort->currentIndex());
    options.startView = static_cast<BrowseStartView>(m_startView->currentIndex());
    options.coverSize = m_coverSize->value();
    options.deviceSummary = m_deviceSummary->isChecked();
    return options;
}

Preferences PreferencesDialog::preferences() const {
    Preferences p;
    p.theme = static_cast<ThemeMode>(m_theme->currentIndex());
    p.accent = m_accent->currentData().toString();
    p.addOptions.losslessTarget = static_cast<LosslessTarget>(m_lossless->currentData().toInt());
    p.addOptions.aacBitrateKbps = m_bitrate->currentData().toInt();
    p.addOptions.setSoundCheck = m_soundCheck->isChecked();
    p.addOptions.skipDuplicates = m_skipDuplicates->isChecked();
    p.addOptions.conversionCacheBytes = m_cache->currentData().toLongLong();
    p.addOptions.processingThreads = m_threads->value();
    p.checkForUpdatesAutomatically = m_checkForUpdates->isChecked();
    p.organizeLibrary = m_organizeLibrary ? m_organizeLibrary->isChecked() : Preferences::load().organizeLibrary;
    return p;
}

}  // namespace mampod
