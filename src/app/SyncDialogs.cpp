#include "app/SyncDialogs.h"

#include "app/Theme.h"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMap>
#include <QPushButton>
#include <QRadioButton>
#include <QTabBar>
#include <QTabWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace mampod {
namespace {

QString folded(const QString& text) {
    return text.trimmed().toCaseFolded();
}

void addChoice(QListWidget* list, const QString& text, const QVariant& value, bool checked) {
    auto* item = new QListWidgetItem(text, list);
    item->setData(Qt::UserRole, value);
    item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
}

void addChoices(QListWidget* list, const QMap<QString, QString>& choices, const QStringList& selected,
                bool useDisplayValue = false) {
    QMap<QString, QString> checked;
    for (const QString& value : selected) checked.insert(folded(value), value);
    for (auto it = choices.cbegin(); it != choices.cend(); ++it) {
        const bool isChecked = checked.contains(it.key());
        const QString value = isChecked ? checked.take(it.key()) : (useDisplayValue ? it.value() : it.key());
        addChoice(list, it.value(), value, isChecked);
    }
    // Keep choices that disappeared from the library since the last sync.
    for (const QString& value : checked) {
        QString label = value;
        label.replace(u'\x1f', QStringLiteral(" — "));
        addChoice(list, label, value, true);
    }
    list->sortItems();
}

template <typename T>
QList<T> checkedChoices(const QListWidget* list) {
    QList<T> values;
    for (int i = 0; i < list->count(); ++i) {
        const auto* item = list->item(i);
        if (item->checkState() == Qt::Checked) values.append(item->data(Qt::UserRole).value<T>());
    }
    return values;
}

QHash<quint64, QString> songLabels(const IpodSnapshot& snapshot) {
    QHash<quint64, QString> labels;
    for (const Track& track : snapshot.tracks) {
        const QString title = track.title.isEmpty() ? QObject::tr("Untitled song") : track.title;
        labels.insert(track.id, track.artist.isEmpty() ? title : QObject::tr("%1 — %2").arg(title, track.artist));
    }
    return labels;
}

}  // namespace

SyncSettingsDialog::SyncSettingsDialog(const QString& deviceName, const IpodSnapshot& library,
                                       const SyncSettings& settings, QWidget* parent)
    : QDialog(parent),
      m_everything(new QRadioButton(tr("Everything"), this)),
      m_selected(new QRadioButton(tr("Selected playlists, artists, albums and genres"), this)),
      m_removeUnknown(new QCheckBox(tr("Remove songs that aren't in my library"), this)),
      m_syncOnConnect(new QCheckBox(tr("Offer to sync when this iPod connects"), this)),
      m_convertLosslessToAac(new QCheckBox(tr("Convert lossless songs to AAC to save space"), this)),
      m_losslessAacBitrate(new QComboBox(this)),
      m_playlists(new QListWidget(this)),
      m_artists(new QListWidget(this)),
      m_albums(new QListWidget(this)),
      m_genres(new QListWidget(this)) {
    setWindowTitle(tr("Sync settings — %1").arg(deviceName));
    resize(630, 610);
    auto* layout = Theme::dialogLayout(*this, tr("Sync Settings"), deviceName);
    auto* mode = Theme::card(*this, tr("Music to sync"));
    layout->addWidget(mode->parentWidget());
    auto* manual = new QRadioButton(tr("Manual (only songs you add yourself; they're kept up to date)"), this);
    mode->addWidget(manual);
    mode->addWidget(m_everything);
    mode->addWidget(m_selected);
    manual->setChecked(settings.mode == SyncMode::Manual);
    m_everything->setChecked(settings.mode == SyncMode::Everything);
    m_selected->setChecked(settings.mode == SyncMode::Selected);

    auto* filter = new QLineEdit(this);
    filter->setProperty("mampodField", true);
    filter->setPlaceholderText(tr("Filter choices"));
    filter->setAccessibleName(tr("Filter choices"));
    filter->setClearButtonEnabled(true);
    layout->addWidget(filter);
    auto* tabs = new QTabWidget(this);
    tabs->setDocumentMode(true);
    Theme::tabs(*tabs->tabBar());
    for (auto* list : {m_playlists, m_artists, m_albums, m_genres}) Theme::list(*list);
    tabs->addTab(m_playlists, tr("Playlists"));
    tabs->addTab(m_artists, tr("Artists"));
    tabs->addTab(m_albums, tr("Albums"));
    tabs->addTab(m_genres, tr("Genres"));
    layout->addWidget(tabs, 1);
    connect(filter, &QLineEdit::textChanged, this, [this](const QString& text) {
        for (auto* list : {m_playlists, m_artists, m_albums, m_genres}) {
            for (int i = 0; i < list->count(); ++i) {
                auto* item = list->item(i);
                item->setHidden(!item->text().contains(text, Qt::CaseInsensitive));
            }
        }
    });

    QList<quint64> missingPlaylists = settings.playlists;
    for (const Playlist& playlist : library.playlists) {
        if (playlist.kind != Playlist::Kind::Normal && playlist.kind != Playlist::Kind::Smart) continue;
        addChoice(m_playlists, playlist.kind == Playlist::Kind::Smart ? tr("%1 (smart)").arg(playlist.name) : playlist.name, QVariant::fromValue(playlist.id), missingPlaylists.removeAll(playlist.id));
    }
    for (quint64 id : missingPlaylists)
        addChoice(m_playlists, tr("Unavailable playlist (%1)").arg(id), QVariant::fromValue(id), true);
    m_playlists->sortItems();

    QMap<QString, QString> artists, albums, genres;
    for (const Track& track : library.tracks) {
        for (const QString& artist : {track.artist, track.albumArtist}) {
            if (!artist.trimmed().isEmpty()) artists.insert(folded(artist), artist.trimmed());
        }
        const QString albumArtist = track.albumArtist.isEmpty() ? track.artist : track.albumArtist;
        if (!track.album.trimmed().isEmpty()) {
            albums.insert(SyncSettings::albumKey(albumArtist, track.album),
                          albumArtist.isEmpty() ? track.album : tr("%1 — %2").arg(track.album, albumArtist));
        }
        if (!track.genre.trimmed().isEmpty()) genres.insert(folded(track.genre), track.genre.trimmed());
    }
    addChoices(m_artists, artists, settings.artists, true);
    addChoices(m_albums, albums, settings.albums);
    addChoices(m_genres, genres, settings.genres, true);

    auto* options = Theme::card(*this, tr("Transfer options"));
    layout->addWidget(options->parentWidget());
    m_removeUnknown->setChecked(settings.removeUnknown);
    options->addWidget(m_removeUnknown);
    auto* warning = new QLabel(tr("These songs will be deleted from the iPod when you sync."), this);
    warning->setWordWrap(true);
    Theme::text(*warning, Theme::Text::Secondary);
    options->addWidget(warning);
    const auto update = [=, this] {
        filter->setEnabled(m_selected->isChecked());
        tabs->setEnabled(m_selected->isChecked());
        m_removeUnknown->setEnabled(!manual->isChecked());
        warning->setVisible(!manual->isChecked() && m_removeUnknown->isChecked());
    };
    connect(manual, &QRadioButton::toggled, this, update);
    connect(m_selected, &QRadioButton::toggled, this, update);
    connect(m_removeUnknown, &QCheckBox::toggled, this, update);
    update();

    m_syncOnConnect->setObjectName(QStringLiteral("syncOnConnect"));
    m_syncOnConnect->setChecked(settings.syncOnConnect);
    options->addWidget(m_syncOnConnect);

    m_convertLosslessToAac->setObjectName(QStringLiteral("convertLosslessToAac"));
    m_convertLosslessToAac->setChecked(settings.convertLosslessToAac);
    options->addWidget(m_convertLosslessToAac);
    auto* bitrateRow = new QHBoxLayout;
    auto* bitrateLabel = new QLabel(tr("AAC bitrate"), this);
    bitrateLabel->setBuddy(m_losslessAacBitrate);
    m_losslessAacBitrate->setObjectName(QStringLiteral("losslessAacBitrate"));
    for (int kbps : {128, 192, 256, 320}) m_losslessAacBitrate->addItem(tr("%1 kbps").arg(kbps), kbps);
    const int bitrateIndex = m_losslessAacBitrate->findData(settings.losslessAacBitrateKbps);
    m_losslessAacBitrate->setCurrentIndex(bitrateIndex >= 0 ? bitrateIndex : m_losslessAacBitrate->findData(256));
    m_losslessAacBitrate->setEnabled(settings.convertLosslessToAac);
    connect(m_convertLosslessToAac, &QCheckBox::toggled, m_losslessAacBitrate, &QWidget::setEnabled);
    bitrateRow->addWidget(bitrateLabel);
    bitrateRow->addWidget(m_losslessAacBitrate);
    bitrateRow->addStretch();
    options->addLayout(bitrateRow);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    Theme::button(*buttons->button(QDialogButtonBox::Save), Theme::Button::Primary);
    Theme::button(*buttons->button(QDialogButtonBox::Cancel), Theme::Button::Secondary);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

SyncSettings SyncSettingsDialog::settings() const {
    SyncSettings settings;
    if (m_everything->isChecked()) settings.mode = SyncMode::Everything;
    if (m_selected->isChecked()) settings.mode = SyncMode::Selected;
    settings.removeUnknown = m_removeUnknown->isChecked();
    settings.syncOnConnect = m_syncOnConnect->isChecked();
    settings.convertLosslessToAac = m_convertLosslessToAac->isChecked();
    settings.losslessAacBitrateKbps = m_losslessAacBitrate->currentData().toInt();
    settings.playlists = checkedChoices<quint64>(m_playlists);
    settings.artists = checkedChoices<QString>(m_artists);
    settings.albums = checkedChoices<QString>(m_albums);
    settings.genres = checkedChoices<QString>(m_genres);
    return settings;
}

SyncPreviewDialog::SyncPreviewDialog(const IpodSnapshot& library, const IpodSnapshot& ipod,
                                     const SyncPlan& plan, QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(tr("Sync iPod"));
    resize(620, 500);
    auto* layout = Theme::dialogLayout(*this, tr("Review Sync"), ipod.device.name);
    auto* tree = new QTreeWidget(this);
    tree->setHeaderHidden(true);
    tree->setAccessibleName(tr("Changes in this sync"));
    tree->setUniformRowHeights(true);
    Theme::list(*tree);

    const auto librarySongs = songLabels(library);
    const auto ipodSongs = songLabels(ipod);
    const QLocale locale;
    auto group = [&](const QString& label, const QList<quint64>& ids, const QHash<quint64, QString>& songs,
                     qsizetype count = -1) {
        if (count < 0) count = ids.size();
        if (count == 0) return static_cast<QTreeWidgetItem*>(nullptr);  // nothing to say
        auto* item = new QTreeWidgetItem(tree, {tr("%1 (%2)").arg(label, locale.toString(count))});
        auto font = tree->font();
        font.setBold(true);
        item->setFont(0, font);
        for (quint64 id : ids)
            new QTreeWidgetItem(item, {songs.value(id, tr("Untitled song"))});
        return item;
    };
    if (!plan.removeUnknown.isEmpty()) {
        group(tr("Not from your library — will be removed"), plan.removeUnknown, ipodSongs)->setExpanded(true);
    }
    QList<quint64> alreadyOnIpod, changedFiles, toAac, toLossless, infoUpdates;
    for (const auto& adoption : plan.adopt) {
        if (!plan.conversionUpdates.contains(adoption.libraryTrackId)) alreadyOnIpod.append(adoption.ipodTrackId);
    }
    for (const auto& link : plan.updateFiles) {
        const auto conversion = plan.conversionUpdates.constFind(link.libraryTrackId);
        if (conversion == plan.conversionUpdates.cend()) changedFiles.append(link.libraryTrackId);
        else if (*conversion) toAac.append(link.libraryTrackId);
        else toLossless.append(link.libraryTrackId);
    }
    for (const auto& edit : plan.updateInfo) infoUpdates.append(edit.trackIds);
    const QSet<quint64> aacAdditions(plan.addAsAac.begin(), plan.addAsAac.end());
    QList<quint64> otherAdditions;
    for (quint64 id : plan.add) {
        if (!aacAdditions.contains(id)) otherAdditions.append(id);
    }
    group(tr("To add"), otherAdditions, librarySongs);
    group(tr("To add as AAC"), plan.addAsAac, librarySongs);
    group(tr("Already on the iPod — won't be copied again"), alreadyOnIpod, ipodSongs);
    group(tr("Changed files to replace"), changedFiles, librarySongs);
    if (auto* groupItem = group(tr("Will be converted to AAC"), toAac, librarySongs))
        groupItem->setExpanded(true);
    if (auto* groupItem = group(tr("Will be copied as lossless"), toLossless, librarySongs))
        groupItem->setExpanded(true);
    group(tr("Song info updates"), infoUpdates, ipodSongs);
    QList<quint64> statsUpdates;
    for (const auto& edit : plan.updateStats) statsUpdates.append(edit.trackIds);
    group(tr("Play counts and ratings to update"), statsUpdates, ipodSongs);
    group(tr("To remove"), plan.remove, ipodSongs);
    group(tr("Kept (not from your library)"), plan.keptUnknownIds, ipodSongs, plan.keepUnknown);
    group(tr("Missing files (skipped)"), plan.missing, librarySongs);

    if (!plan.playlists.isEmpty()) {
        auto* playlists = group(tr("Playlists"), {}, {}, plan.playlists.size());
        using Kind = SyncPlaylistChange::Kind;
        for (const auto& change : plan.playlists) {
            QString label;
            switch (change.kind) {
                case Kind::Create: label = tr("Create %1"); break;
                case Kind::Update: label = tr("Update %1"); break;
                case Kind::Remove: label = tr("Remove %1"); break;
                case Kind::Adopt: label = tr("Use the iPod's playlist %1"); break;
            }
            QString name = change.name;
            if (change.rules) name = tr("%1 (smart, live)").arg(name);
            auto* item = new QTreeWidgetItem(playlists, {label.arg(name)});
            if (!change.smartFallbackReason.isEmpty()) {
                // The iPod gets the songs that match today, as a normal playlist.
                item->setText(0, tr("%1, as a normal playlist").arg(label.arg(change.name)));
                new QTreeWidgetItem(item, {change.smartFallbackReason});
                item->setExpanded(true);
            }
        }
        playlists->setExpanded(true);
    }

    // The net change in used space. The fit check also allows for files held
    // while songs are replaced and a safety margin, which aren't shown here.
    const qint64 net = plan.bytesToAdd - plan.bytesToRemove;
    const QString free = locale.formattedDataSize(plan.freeBytes);
    const QString space = net > 0   ? tr("About %1 needed · %2 free").arg(locale.formattedDataSize(net), free)
                          : net < 0 ? tr("About %1 freed · %2 free").arg(locale.formattedDataSize(-net), free)
                                    : tr("%1 free").arg(free);
    auto* storage = Theme::card(*this, tr("Storage"));
    auto* spaceLabel = new QLabel(space, this);
    spaceLabel->setWordWrap(true);
    storage->addWidget(spaceLabel);
    const QString formatSpace = locale.formattedDataSize(qAbs(plan.conversionBytesSaved));
    const bool repeatsSpace = (plan.conversionBytesSaved < 0 && formatSpace == locale.formattedDataSize(net)) ||
                              (plan.conversionBytesSaved > 0 && formatSpace == locale.formattedDataSize(-net));
    if (plan.conversionBytesSaved != 0 && !repeatsSpace) {
        const QString estimate = plan.conversionBytesSaved > 0
            ? tr("Format changes save about %1") : tr("Format changes need about %1 more");
        storage->addWidget(Theme::label(estimate.arg(formatSpace), Theme::Text::Secondary, this));
    }
    if (!plan.fits()) {
        auto* warning = new QLabel(net <= plan.freeBytes
            ? tr("There isn't enough space to complete this sync: while songs are replaced, it needs about %1 free. "
                 "Free up space on the iPod or change Sync Settings.").arg(locale.formattedDataSize(plan.bytesNeeded()))
            : tr("There isn't enough space to complete this sync. Free up space on the iPod or change Sync Settings."), this);
        warning->setWordWrap(true);
        storage->addWidget(warning);
    }
    layout->addWidget(storage->parentWidget());
    layout->addWidget(tree, 1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    auto* sync = buttons->addButton(tr("Sync"), QDialogButtonBox::AcceptRole);
    Theme::button(*sync, Theme::Button::Primary);
    sync->setEnabled(plan.fits());
    buttons->button(QDialogButtonBox::Cancel)->setDefault(true);
    // Start on the buttons: focus on the list draws an outline around its
    // first row, which looks like it's selected.
    buttons->button(QDialogButtonBox::Cancel)->setFocus();
    auto* settings = buttons->addButton(tr("Sync Settings…"), QDialogButtonBox::ActionRole);
    Theme::button(*settings, Theme::Button::Secondary);
    Theme::button(*buttons->button(QDialogButtonBox::Cancel), Theme::Button::Secondary);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(settings, &QPushButton::clicked, this, [this] { done(OpenSettings); });
    layout->addWidget(buttons);
}

SyncSummaryDialog::SyncSummaryDialog(const QString& deviceName, const SyncPlan& plan, QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(tr("Sync %1").arg(deviceName));
    resize(480, 218);
    auto* layout = Theme::dialogLayout(*this, tr("Sync %1").arg(deviceName));
    auto* counts = new QHBoxLayout;
    const auto addCount = [&](const QString& name, qsizetype total, const QString& objectName = {}) {
        auto* card = Theme::card(*this);
        auto* value = Theme::label(QLocale().toString(total), Theme::Text::Title, this);
        value->setObjectName(objectName);
        card->addWidget(value);
        card->addWidget(Theme::label(name, Theme::Text::Secondary, this));
        counts->addWidget(card->parentWidget(), 1);
    };
    addCount(tr("Songs to add"), plan.add.size(), QStringLiteral("syncAddCount"));
    addCount(tr("Songs to remove"), plan.remove.size(), QStringLiteral("syncRemoveCount"));
    if (const auto updates = plan.updateFiles.size() + plan.updateInfo.size(); updates > 0)
        addCount(tr("Updates"), updates);
    layout->addLayout(counts);

    QStringList other;
    if (!plan.updateStats.isEmpty()) other.append(tr("%L1 play count and rating updates").arg(plan.updateStats.size()));
    if (!plan.adopt.isEmpty()) other.append(tr("%L1 songs to link").arg(plan.adopt.size()));
    if (!plan.playlists.isEmpty()) other.append(tr("%L1 playlist changes").arg(plan.playlists.size()));
    if (!other.isEmpty()) layout->addWidget(Theme::label(other.join(u'\n'), Theme::Text::Secondary, this));
    layout->addStretch();
    auto* buttons = new QDialogButtonBox(this);
    auto* sync = buttons->addButton(tr("Sync"), QDialogButtonBox::AcceptRole);
    auto* details = buttons->addButton(tr("Review…"), QDialogButtonBox::ActionRole);
    auto* later = buttons->addButton(tr("Not now"), QDialogButtonBox::RejectRole);
    Theme::button(*sync, Theme::Button::Primary);
    for (auto* button : {details, later}) Theme::button(*button, Theme::Button::Secondary);
    sync->setEnabled(plan.fits());
    later->setDefault(true);
    later->setFocus();
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(details, &QPushButton::clicked, this, [this] { done(Review); });
    layout->addWidget(buttons);
}

}  // namespace mampod
