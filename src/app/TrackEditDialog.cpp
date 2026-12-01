#include "app/TrackEditDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include <functional>

namespace mampod {
namespace {

// The single shared value, or a null QString if values differ.
QString common(const QStringList& values, bool* mixed) {
    *mixed = false;
    if (values.isEmpty()) return {};
    for (const QString& v : values) {
        if (v != values.first()) {
            *mixed = true;
            return {};
        }
    }
    return values.first();
}

QString numberText(int n) {
    return n > 0 ? QString::number(n) : QString();
}

template <typename F>
QStringList collect(const QVector<Track>& tracks, F f) {
    QStringList out;
    out.reserve(tracks.size());
    for (const Track& t : tracks) out << f(t);
    return out;
}

}  // namespace

TrackEditDialog::TrackEditDialog(const QVector<Track>& tracks, QWidget* parent) : QDialog(parent), m_tracks(tracks) {
    setWindowTitle(tracks.size() == 1 ? tr("Song Info — %1").arg(tracks.first().title)
                                      : tr("Edit %n Songs", nullptr, static_cast<int>(tracks.size())));
    setMinimumWidth(520);

    auto* form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);

    auto row = [&](TrackField field, const QString& label, auto getter) {
        form->addRow(label, addText(field, label, collect(m_tracks, getter)));
    };
    row(TrackField::Title, tr("Title"), [](const Track& t) { return t.title; });
    row(TrackField::Artist, tr("Artist"), [](const Track& t) { return t.artist; });
    row(TrackField::AlbumArtist, tr("Album artist"), [](const Track& t) { return t.albumArtist; });
    row(TrackField::Album, tr("Album"), [](const Track& t) { return t.album; });
    row(TrackField::Genre, tr("Genre"), [](const Track& t) { return t.genre; });
    row(TrackField::Composer, tr("Composer"), [](const Track& t) { return t.composer; });
    row(TrackField::Comment, tr("Comment"), [](const Track& t) { return t.comment; });

    // Numbers: "Track 3 of 12", "Disc 1 of 2", "Year".
    auto pair = [&](TrackField a, TrackField b, auto getA, auto getB) {
        auto* box = new QHBoxLayout;
        box->addWidget(addNumber(a, collect(m_tracks, getA)));
        box->addWidget(new QLabel(tr("of"), this));
        box->addWidget(addNumber(b, collect(m_tracks, getB)));
        box->addStretch();
        return box;
    };
    form->addRow(tr("Track"), pair(TrackField::TrackNumber, TrackField::TrackCount,
                                   [](const Track& t) { return numberText(t.trackNumber); },
                                   [](const Track& t) { return numberText(t.trackCount); }));
    form->addRow(tr("Disc"), pair(TrackField::DiscNumber, TrackField::DiscCount,
                                  [](const Track& t) { return numberText(t.discNumber); },
                                  [](const Track& t) { return numberText(t.discCount); }));
    auto* yearBox = new QHBoxLayout;
    yearBox->addWidget(addNumber(TrackField::Year, collect(m_tracks, [](const Track& t) { return numberText(t.year); })));
    yearBox->addStretch();
    form->addRow(tr("Year"), yearBox);

    // Rating.
    m_rating = new QComboBox(this);
    m_rating->addItem(tr("None"), 0);
    for (int stars = 1; stars <= 5; ++stars) m_rating->addItem(QString(stars, QChar(0x2605)), stars);
    bool mixed = false;
    const QString rating = common(collect(m_tracks, [](const Track& t) { return QString::number(t.rating); }), &mixed);
    if (mixed) {
        m_rating->addItem(tr("Mixed"), -1);
        m_rating->setCurrentIndex(m_rating->count() - 1);
    } else {
        m_rating->setCurrentIndex(rating.toInt());
    }
    connect(m_rating, &QComboBox::activated, this, [this] { m_ratingDirty = m_rating->currentData().toInt() >= 0; });
    form->addRow(tr("Rating"), m_rating);

    // Compilation.
    m_compilation = new QCheckBox(tr("Part of a compilation (various artists)"), this);
    const QString comp = common(collect(m_tracks, [](const Track& t) { return t.compilation ? QStringLiteral("1") : QStringLiteral("0"); }), &mixed);
    m_compilation->setTristate(mixed);
    m_compilation->setCheckState(mixed ? Qt::PartiallyChecked : comp == u"1" ? Qt::Checked : Qt::Unchecked);
    connect(m_compilation, &QCheckBox::clicked, this, [this] {
        m_compilation->setTristate(false);
        m_compilationDirty = true;
    });
    form->addRow(QString(), m_compilation);

    // Artwork.
    auto* artBox = new QHBoxLayout;
    m_artworkLabel = new QLabel(tr("Unchanged"), this);
    m_artworkLabel->setForegroundRole(QPalette::PlaceholderText);
    auto* choose = new QPushButton(tr("Choose Image…"), this);
    auto* remove = new QPushButton(tr("Remove"), this);
    artBox->addWidget(m_artworkLabel, 1);
    artBox->addWidget(choose);
    artBox->addWidget(remove);
    connect(choose, &QPushButton::clicked, this, [this] {
        const QString file = QFileDialog::getOpenFileName(this, tr("Choose Artwork"), QString(),
                                                          tr("Images (*.jpg *.jpeg *.png *.bmp)"));
        if (file.isEmpty()) return;
        m_artworkFile = file;
        m_removeArtwork = false;
        m_artworkLabel->setText(QFileInfo(file).fileName());
    });
    connect(remove, &QPushButton::clicked, this, [this] {
        m_artworkFile.clear();
        m_removeArtwork = true;
        m_artworkLabel->setText(tr("Will be removed"));
    });
    form->addRow(tr("Artwork"), artBox);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* layout = new QVBoxLayout(this);
    if (m_tracks.size() > 1) {
        auto* hint = new QLabel(tr("Only the fields you change are applied to all %n songs.", nullptr,
                                   static_cast<int>(m_tracks.size())),
                                this);
        hint->setForegroundRole(QPalette::PlaceholderText);
        layout->addWidget(hint);
    }
    layout->addLayout(form);
    layout->addWidget(buttons);
}

QLineEdit* TrackEditDialog::addText(TrackField field, const QString&, const QStringList& values) {
    auto* edit = new QLineEdit(this);
    bool mixed = false;
    edit->setText(common(values, &mixed));
    if (mixed) edit->setPlaceholderText(tr("Mixed"));
    connect(edit, &QLineEdit::textEdited, this, [this, field] { m_dirty[field] = true; });
    m_text.insert(field, edit);
    return edit;
}

QLineEdit* TrackEditDialog::addNumber(TrackField field, const QStringList& values) {
    QLineEdit* edit = addText(field, QString(), values);
    edit->setValidator(new QIntValidator(0, 9999, edit));
    edit->setMaximumWidth(edit->fontMetrics().horizontalAdvance(QStringLiteral("00000000")));
    return edit;
}

TrackEdit TrackEditDialog::edit() const {
    TrackEdit e;
    for (const Track& t : m_tracks) e.trackIds << t.id;
    static const QList<TrackField> numeric{TrackField::Year, TrackField::TrackNumber, TrackField::TrackCount,
                                           TrackField::DiscNumber, TrackField::DiscCount};
    for (auto it = m_text.cbegin(); it != m_text.cend(); ++it) {
        if (!m_dirty.value(it.key())) continue;
        const QString text = it.value()->text();
        e.fields.insert(it.key(), numeric.contains(it.key()) ? QVariant(text.toInt()) : QVariant(text));
    }
    if (m_ratingDirty) e.fields.insert(TrackField::Rating, m_rating->currentData().toInt());
    if (m_compilationDirty) e.fields.insert(TrackField::Compilation, m_compilation->checkState() == Qt::Checked);
    e.artworkFile = m_artworkFile;
    e.removeArtwork = m_removeArtwork;
    if (e.fields.isEmpty() && e.artworkFile.isEmpty() && !e.removeArtwork) e.trackIds.clear();
    return e;
}

}  // namespace mampod
