#include "app/SmartPlaylistDialog.h"

#include "library/PlaylistNames.h"
#include "library/Plural.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateEdit>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QTimeEdit>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <functional>
#include <limits>

namespace mampod {

namespace {

const QList<SmartField> kFields = {
    SmartField::Title,       SmartField::Artist,     SmartField::AlbumArtist, SmartField::Album,
    SmartField::Genre,       SmartField::Composer,   SmartField::Comment,     SmartField::Year,
    SmartField::Rating,      SmartField::PlayCount,  SmartField::SkipCount,   SmartField::LastPlayed,
    SmartField::LastSkipped, SmartField::DateAdded,  SmartField::Time,        SmartField::TrackNumber,
    SmartField::DiscNumber,  SmartField::Bitrate,    SmartField::SampleRate,  SmartField::Kind,
    SmartField::Compilation, SmartField::Playlist,
};

qint64 startOfDay(const QDate& date) { return date.startOfDay().toMSecsSinceEpoch(); }
qint64 endOfDay(const QDate& date) { return date.addDays(1).startOfDay().toMSecsSinceEpoch() - 1; }
QDate dateOf(qint64 ms) {
    return ms > 0 ? QDateTime::fromMSecsSinceEpoch(ms).date() : QDate::currentDate();
}

QComboBox* starsCombo(QWidget* parent) {
    auto* combo = new QComboBox(parent);
    combo->addItem(SmartPlaylistDialog::tr("No rating"), 0);
    for (int stars = 1; stars <= 5; ++stars) combo->addItem(QString(stars, QChar(0x2605)), stars);
    return combo;
}

QSpinBox* numberSpin(QWidget* parent) {
    auto* spin = new QSpinBox(parent);
    spin->setRange(0, std::numeric_limits<int>::max());
    spin->setMinimumWidth(90);
    return spin;
}

QTimeEdit* timeEdit(QWidget* parent) {
    auto* edit = new QTimeEdit(parent);
    edit->setDisplayFormat(QStringLiteral("H:mm:ss"));
    return edit;
}

QDateEdit* dateEdit(QWidget* parent) {
    auto* edit = new QDateEdit(QDate::currentDate(), parent);
    edit->setCalendarPopup(true);
    return edit;
}

}  // namespace

// One rule: field, operator and a value editor that fits both.
class SmartRuleRow : public QWidget {
public:
    SmartRuleRow(const QList<SmartPlaylistDialog::PlaylistChoice>& playlists, QWidget* parent)
        : QWidget(parent) {
        auto* layout = new QHBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        m_field = new QComboBox(this);
        for (SmartField field : kFields) {
            if (field == SmartField::Playlist && playlists.isEmpty()) continue;
            m_field->addItem(SmartPlaylistDialog::fieldName(field), static_cast<int>(field));
        }
        m_op = new QComboBox(this);
        m_text = new QLineEdit(this);
        m_number = numberSpin(this);
        m_numberTo = numberSpin(this);
        m_rating = starsCombo(this);
        m_ratingTo = starsCombo(this);
        m_time = timeEdit(this);
        m_timeTo = timeEdit(this);
        m_date = dateEdit(this);
        m_dateTo = dateEdit(this);
        m_count = numberSpin(this);
        m_count->setRange(1, 100000);
        m_unit = new QComboBox(this);
        m_unit->addItem(SmartPlaylistDialog::tr("days"), static_cast<int>(SmartUnit::Days));
        m_unit->addItem(SmartPlaylistDialog::tr("weeks"), static_cast<int>(SmartUnit::Weeks));
        m_unit->addItem(SmartPlaylistDialog::tr("months"), static_cast<int>(SmartUnit::Months));
        m_yesNo = new QComboBox(this);
        m_yesNo->addItem(SmartPlaylistDialog::tr("Yes"), 1);
        m_yesNo->addItem(SmartPlaylistDialog::tr("No"), 0);
        m_playlist = new QComboBox(this);
        for (const auto& choice : playlists) m_playlist->addItem(choice.name, choice.id);
        m_to = new QLabel(SmartPlaylistDialog::tr("to"), this);
        remove = new QToolButton(this);
        remove->setText(QStringLiteral("−"));
        remove->setToolTip(SmartPlaylistDialog::tr("Remove this rule"));
        add = new QToolButton(this);
        add->setText(QStringLiteral("+"));
        add->setToolTip(SmartPlaylistDialog::tr("Add a rule"));

        layout->addWidget(m_field);
        layout->addWidget(m_op);
        // Only the editors that fit the field and operator are shown; the
        // second value of a range follows "to".
        for (QWidget* w : std::initializer_list<QWidget*>{m_text, m_number, m_rating, m_time, m_date, m_count,
                                                          m_unit, m_yesNo, m_playlist, m_to, m_numberTo,
                                                          m_ratingTo, m_timeTo, m_dateTo})
            layout->addWidget(w);
        layout->addStretch();
        layout->addWidget(remove);
        layout->addWidget(add);
        m_text->setMinimumWidth(160);
        m_text->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

        connect(m_field, &QComboBox::currentIndexChanged, this, [this] { fieldChanged(); });
        connect(m_op, &QComboBox::currentIndexChanged, this, [this] { showValueEditors(); });
        // Any edit refreshes the dialog's count of matching songs.
        const auto changed = [this] { if (onChange) onChange(); };
        for (QComboBox* c : {m_field, m_op, m_rating, m_ratingTo, m_unit, m_yesNo, m_playlist})
            connect(c, &QComboBox::currentIndexChanged, this, changed);
        for (QSpinBox* spin : {m_number, m_numberTo, m_count})
            connect(spin, &QSpinBox::valueChanged, this, changed);
        for (QDateTimeEdit* edit : std::initializer_list<QDateTimeEdit*>{m_time, m_timeTo, m_date, m_dateTo})
            connect(edit, &QDateTimeEdit::dateTimeChanged, this, changed);
        connect(m_text, &QLineEdit::textChanged, this, changed);
        fieldChanged();
    }

    SmartField field() const { return static_cast<SmartField>(m_field->currentData().toInt()); }
    SmartOp op() const { return static_cast<SmartOp>(m_op->currentData().toInt()); }

    void setRule(const SmartRule& rule) {
        int index = m_field->findData(static_cast<int>(rule.field));
        if (index < 0) index = 0;
        m_field->setCurrentIndex(index);
        fieldChanged();
        index = m_op->findData(static_cast<int>(rule.op));
        if (index >= 0) m_op->setCurrentIndex(index);
        showValueEditors();

        const SmartField f = field();
        if (isTextField(f)) {
            m_text->setText(rule.text);
        } else if (f == SmartField::Rating) {
            m_rating->setCurrentIndex(std::clamp(static_cast<int>(rule.value), 0, 5));
            m_ratingTo->setCurrentIndex(std::clamp(static_cast<int>(rule.to), 0, 5));
        } else if (f == SmartField::Time) {
            m_time->setTime(QTime(0, 0).addSecs(static_cast<int>(rule.value)));
            m_timeTo->setTime(QTime(0, 0).addSecs(static_cast<int>(rule.to)));
        } else if (isDateField(f)) {
            if (rule.op == SmartOp::InTheLast || rule.op == SmartOp::NotInTheLast) {
                m_count->setValue(static_cast<int>(rule.value));
                m_unit->setCurrentIndex(m_unit->findData(static_cast<int>(rule.unit)));
            } else {
                m_date->setDate(dateOf(rule.value));
                m_dateTo->setDate(dateOf(rule.to));
            }
        } else if (f == SmartField::Compilation) {
            // The editor only offers "is Yes/No"; "is not Yes" (as an iPod stores it) is "is No".
            const bool yes = (rule.value != 0) == (rule.op != SmartOp::IsNot);
            m_yesNo->setCurrentIndex(yes ? 0 : 1);
        } else if (f == SmartField::Playlist) {
            int i = m_playlist->findData(static_cast<quint64>(rule.value));
            if (i < 0) {
                // The playlist was deleted: keep the rule as it is (it matches
                // nothing) rather than quietly pointing it somewhere else.
                m_playlist->addItem(SmartPlaylistDialog::tr("(deleted playlist)"), static_cast<quint64>(rule.value));
                i = m_playlist->count() - 1;
            }
            m_playlist->setCurrentIndex(i);
        } else {
            m_number->setValue(static_cast<int>(std::clamp<qint64>(rule.value, 0, m_number->maximum())));
            m_numberTo->setValue(static_cast<int>(std::clamp<qint64>(rule.to, 0, m_numberTo->maximum())));
        }
    }

    SmartRule rule() const {
        SmartRule rule;
        rule.field = field();
        rule.op = op();
        const bool range = rule.op == SmartOp::InRange;
        if (isTextField(rule.field)) {
            rule.text = m_text->text().trimmed();
        } else if (rule.field == SmartField::Rating) {
            rule.value = m_rating->currentData().toInt();
            if (range) rule.to = m_ratingTo->currentData().toInt();
        } else if (rule.field == SmartField::Time) {
            rule.value = QTime(0, 0).secsTo(m_time->time());
            if (range) rule.to = QTime(0, 0).secsTo(m_timeTo->time());
        } else if (isDateField(rule.field)) {
            switch (rule.op) {
                case SmartOp::InTheLast:
                case SmartOp::NotInTheLast:
                    rule.value = m_count->value();
                    rule.unit = static_cast<SmartUnit>(m_unit->currentData().toInt());
                    break;
                // "After" a day means after the whole day; "before" means
                // before it starts. A range includes both days.
                case SmartOp::GreaterThan: rule.value = endOfDay(m_date->date()); break;
                case SmartOp::InRange:
                    rule.value = startOfDay(std::min(m_date->date(), m_dateTo->date()));
                    rule.to = endOfDay(std::max(m_date->date(), m_dateTo->date()));
                    break;
                default: rule.value = startOfDay(m_date->date()); break;
            }
        } else if (rule.field == SmartField::Compilation) {
            rule.value = m_yesNo->currentData().toInt();
        } else if (rule.field == SmartField::Playlist) {
            rule.value = static_cast<qint64>(m_playlist->currentData().toULongLong());
        } else {
            rule.value = m_number->value();
            if (range) rule.to = m_numberTo->value();
        }
        if (range && !isDateField(rule.field) && rule.to < rule.value) std::swap(rule.value, rule.to);
        return rule;
    }

    QToolButton* remove;
    QToolButton* add;
    std::function<void()> onChange;

private:
    void fieldChanged() {
        const SmartField f = field();
        const SmartOp previous = m_op->count() ? op() : SmartOp::Contains;
        QSignalBlocker block(m_op);
        m_op->clear();
        for (SmartOp op : smartOpsFor(f)) {
            if (f == SmartField::Compilation && op == SmartOp::IsNot) continue;  // "is No" says it
            m_op->addItem(SmartPlaylistDialog::opName(f, op), static_cast<int>(op));
        }
        const int keep = m_op->findData(static_cast<int>(previous));
        m_op->setCurrentIndex(keep >= 0 ? keep : 0);
        showValueEditors();
    }

    void showValueEditors() {
        const SmartField f = field();
        const SmartOp o = op();
        const bool range = o == SmartOp::InRange;
        const bool last = o == SmartOp::InTheLast || o == SmartOp::NotInTheLast;
        const bool number = !isTextField(f) && !isDateField(f) && f != SmartField::Rating && f != SmartField::Time &&
                            f != SmartField::Compilation && f != SmartField::Playlist;
        m_text->setVisible(isTextField(f));
        m_number->setVisible(number);
        m_numberTo->setVisible(number && range);
        m_rating->setVisible(f == SmartField::Rating);
        m_ratingTo->setVisible(f == SmartField::Rating && range);
        m_time->setVisible(f == SmartField::Time);
        m_timeTo->setVisible(f == SmartField::Time && range);
        m_date->setVisible(isDateField(f) && !last);
        m_dateTo->setVisible(isDateField(f) && range);
        m_count->setVisible(isDateField(f) && last);
        m_unit->setVisible(isDateField(f) && last);
        m_yesNo->setVisible(f == SmartField::Compilation);
        m_playlist->setVisible(f == SmartField::Playlist);
        m_to->setVisible(range);
    }

    QComboBox* m_field;
    QComboBox* m_op;
    QLineEdit* m_text;
    QSpinBox* m_number;
    QSpinBox* m_numberTo;
    QComboBox* m_rating;
    QComboBox* m_ratingTo;
    QTimeEdit* m_time;
    QTimeEdit* m_timeTo;
    QDateEdit* m_date;
    QDateEdit* m_dateTo;
    QSpinBox* m_count;
    QComboBox* m_unit;
    QComboBox* m_yesNo;
    QComboBox* m_playlist;
    QLabel* m_to;
};

QString SmartPlaylistDialog::fieldName(SmartField field) {
    switch (field) {
        case SmartField::Title: return tr("Title");
        case SmartField::Artist: return tr("Artist");
        case SmartField::AlbumArtist: return tr("Album Artist");
        case SmartField::Album: return tr("Album");
        case SmartField::Genre: return tr("Genre");
        case SmartField::Composer: return tr("Composer");
        case SmartField::Comment: return tr("Comment");
        case SmartField::Kind: return tr("Kind");
        case SmartField::Year: return tr("Year");
        case SmartField::Rating: return tr("Rating");
        case SmartField::PlayCount: return tr("Plays");
        case SmartField::SkipCount: return tr("Skips");
        case SmartField::Time: return tr("Time");
        case SmartField::Bitrate: return tr("Bit Rate (kbps)");
        case SmartField::SampleRate: return tr("Sample Rate (Hz)");
        case SmartField::TrackNumber: return tr("Track Number");
        case SmartField::DiscNumber: return tr("Disc Number");
        case SmartField::DateAdded: return tr("Date Added");
        case SmartField::LastPlayed: return tr("Last Played");
        case SmartField::LastSkipped: return tr("Last Skipped");
        case SmartField::Compilation: return tr("Compilation");
        case SmartField::Playlist: return tr("Playlist");
    }
    return {};
}

QString SmartPlaylistDialog::opName(SmartField field, SmartOp op) {
    const bool date = isDateField(field);
    switch (op) {
        case SmartOp::Is: return tr("is");
        case SmartOp::IsNot: return tr("is not");
        case SmartOp::Contains: return tr("contains");
        case SmartOp::DoesNotContain: return tr("does not contain");
        case SmartOp::StartsWith: return tr("starts with");
        case SmartOp::EndsWith: return tr("ends with");
        case SmartOp::GreaterThan: return date ? tr("is after") : tr("is greater than");
        case SmartOp::LessThan: return date ? tr("is before") : tr("is less than");
        case SmartOp::InRange: return tr("is in the range");
        case SmartOp::InTheLast: return tr("is in the last");
        case SmartOp::NotInTheLast: return tr("is not in the last");
    }
    return {};
}

SmartPlaylistDialog::SmartPlaylistDialog(const QString& title, const QString& name, const SmartRules& rules,
                                         const QList<PlaylistChoice>& playlists, const QStringList& takenNames,
                                         QWidget* parent)
    : QDialog(parent), m_playlists(playlists), m_takenNames(takenNames) {
    setWindowTitle(title);
    setSizeGripEnabled(true);
    auto* layout = new QVBoxLayout(this);

    auto* form = new QFormLayout;
    m_name = new QLineEdit(name, this);
    form->addRow(tr("Name:"), m_name);
    layout->addLayout(form);

    auto* matchRow = new QHBoxLayout;
    matchRow->addWidget(new QLabel(tr("Match"), this));
    m_match = new QComboBox(this);
    m_match->addItem(tr("all"), true);
    m_match->addItem(tr("any"), false);
    m_match->setCurrentIndex(rules.matchAll ? 0 : 1);
    matchRow->addWidget(m_match);
    matchRow->addWidget(new QLabel(tr("of the following rules:"), this));
    matchRow->addStretch();
    auto* addFirst = new QPushButton(tr("Add Rule"), this);
    matchRow->addWidget(addFirst);
    layout->addLayout(matchRow);

    auto* rulesWidget = new QWidget(this);
    m_rulesLayout = new QVBoxLayout(rulesWidget);
    m_rulesLayout->setContentsMargins(0, 0, 0, 0);
    m_rulesLayout->addStretch();
    auto* scroll = new QScrollArea(this);
    scroll->setWidget(rulesWidget);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    layout->addWidget(scroll, 1);
    connect(addFirst, &QPushButton::clicked, this, [this] {
        SmartRule rule;
        addRule(rule);
    });

    m_hint = new QLabel(this);
    m_hint->setWordWrap(true);
    m_hint->setEnabled(false);
    layout->addWidget(m_hint);

    auto* limitRow = new QHBoxLayout;
    m_limit = new QCheckBox(tr("Limit to"), this);
    m_limit->setChecked(rules.limit);
    m_limitValue = new QSpinBox(this);
    m_limitValue->setRange(1, 1000000);
    m_limitValue->setValue(std::max(1, rules.limitValue));
    m_limitType = new QComboBox(this);
    m_limitType->addItem(tr("songs"), static_cast<int>(SmartLimitType::Songs));
    m_limitType->addItem(tr("minutes"), static_cast<int>(SmartLimitType::Minutes));
    m_limitType->addItem(tr("hours"), static_cast<int>(SmartLimitType::Hours));
    m_limitType->addItem(tr("MB"), static_cast<int>(SmartLimitType::MB));
    m_limitType->addItem(tr("GB"), static_cast<int>(SmartLimitType::GB));
    m_limitType->setCurrentIndex(m_limitType->findData(static_cast<int>(rules.limitType)));
    m_limitSort = new QComboBox(this);
    const QList<QPair<SmartLimitSort, QString>> sorts = {
        {SmartLimitSort::Random, tr("random")},
        {SmartLimitSort::Title, tr("title")},
        {SmartLimitSort::Album, tr("album")},
        {SmartLimitSort::Artist, tr("artist")},
        {SmartLimitSort::Genre, tr("genre")},
        {SmartLimitSort::HighestRating, tr("highest rating")},
        {SmartLimitSort::LowestRating, tr("lowest rating")},
        {SmartLimitSort::MostRecentlyPlayed, tr("most recently played")},
        {SmartLimitSort::LeastRecentlyPlayed, tr("least recently played")},
        {SmartLimitSort::MostOftenPlayed, tr("most often played")},
        {SmartLimitSort::LeastOftenPlayed, tr("least often played")},
        {SmartLimitSort::MostRecentlyAdded, tr("most recently added")},
        {SmartLimitSort::LeastRecentlyAdded, tr("least recently added")},
    };
    for (const auto& [sort, label] : sorts) m_limitSort->addItem(label, static_cast<int>(sort));
    m_limitSort->setCurrentIndex(m_limitSort->findData(static_cast<int>(rules.limitSort)));
    limitRow->addWidget(m_limit);
    limitRow->addWidget(m_limitValue);
    limitRow->addWidget(m_limitType);
    limitRow->addWidget(new QLabel(tr("selected by"), this));
    limitRow->addWidget(m_limitSort);
    limitRow->addStretch();
    layout->addLayout(limitRow);
    connect(m_limit, &QCheckBox::toggled, this, [this] { updateState(); updateCount(); });
    connect(m_match, &QComboBox::currentIndexChanged, this, [this] { updateCount(); });
    connect(m_limitValue, &QSpinBox::valueChanged, this, [this] { updateCount(); });
    connect(m_limitType, &QComboBox::currentIndexChanged, this, [this] { updateCount(); });
    connect(m_limitSort, &QComboBox::currentIndexChanged, this, [this] { updateCount(); });

    m_liveUpdate = new QCheckBox(tr("Live updating (an iPod updates the list as you listen)"), this);
    m_liveUpdate->setChecked(rules.liveUpdate);
    layout->addWidget(m_liveUpdate);

    m_count = new QLabel(this);
    m_count->hide();
    m_countTimer = new QTimer(this);
    m_countTimer->setSingleShot(true);
    m_countTimer->setInterval(150);
    connect(m_countTimer, &QTimer::timeout, this, [this] {
        const int count = matchingSongs();
        m_count->setText(tr("%1 match right now.").arg(plural(count, "song", "songs")));
        m_count->setVisible(count >= 0);
    });
    auto* bottom = new QHBoxLayout;
    bottom->addWidget(m_count, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    bottom->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addLayout(bottom);

    for (const SmartRule& rule : rules.rules) addRule(rule);
    if (rules.rules.isEmpty() && !rules.limit) addRule(SmartRule{});
    updateState();
    resize(820, 320);  // room for a few rules; it scrolls beyond that
    m_name->setFocus();
    m_name->selectAll();
}

void SmartPlaylistDialog::setPreviewLibrary(SnapshotPtr snapshot) {
    m_preview = std::move(snapshot);
    updateCount();
}

void SmartPlaylistDialog::updateCount() {
    if (!m_preview) {
        m_count->hide();
        return;
    }
    // Debounced: typing in a text rule doesn't re-evaluate on every key.
    m_countTimer->start();
}

int SmartPlaylistDialog::matchingSongs() const {
    return m_preview ? static_cast<int>(evaluateSmartRules(rules(), *m_preview, QDateTime::currentDateTime()).size())
                     : -1;
}

SmartRuleRow* SmartPlaylistDialog::addRule(const SmartRule& rule) {
    auto* row = new SmartRuleRow(m_playlists, this);
    row->setRule(rule);
    row->onChange = [this] { updateCount(); };
    m_rulesLayout->insertWidget(m_rulesLayout->count() - 1, row);
    m_rows.append(row);
    connect(row->remove, &QToolButton::clicked, this, [this, row] { removeRule(row); });
    connect(row->add, &QToolButton::clicked, this, [this, row] {
        // A new rule goes below this one, starting as a copy of its field.
        SmartRule next;
        next.field = row->field();
        next.op = smartOpsFor(next.field).value(0);
        auto* added = addRule(next);
        m_rulesLayout->removeWidget(added);
        m_rulesLayout->insertWidget(m_rulesLayout->indexOf(row) + 1, added);
        m_rows.removeOne(added);
        m_rows.insert(m_rows.indexOf(row) + 1, added);
    });
    updateState();
    return row;
}

void SmartPlaylistDialog::removeRule(SmartRuleRow* row) {
    m_rows.removeOne(row);
    row->deleteLater();
    row->hide();
    updateState();
    updateCount();
}

void SmartPlaylistDialog::updateState() {
    m_match->setEnabled(m_rows.size() > 1);
    m_limitValue->setEnabled(m_limit->isChecked());
    m_limitType->setEnabled(m_limit->isChecked());
    m_limitSort->setEnabled(m_limit->isChecked());
    if (m_rows.isEmpty())
        m_hint->setText(m_limit->isChecked() ? tr("With no rules, the limit picks from every song.")
                                             : tr("With no rules and no limit, every song matches."));
    else
        m_hint->clear();
    m_hint->setVisible(!m_hint->text().isEmpty());
}

QString SmartPlaylistDialog::name() const { return m_name->text().trimmed(); }

SmartRules SmartPlaylistDialog::rules() const {
    SmartRules rules;
    rules.matchAll = m_match->currentData().toBool();
    for (const SmartRuleRow* row : m_rows) rules.rules << row->rule();
    rules.limit = m_limit->isChecked();
    rules.limitType = static_cast<SmartLimitType>(m_limitType->currentData().toInt());
    rules.limitValue = m_limitValue->value();
    rules.limitSort = static_cast<SmartLimitSort>(m_limitSort->currentData().toInt());
    rules.liveUpdate = m_liveUpdate->isChecked();
    return rules;
}

void SmartPlaylistDialog::accept() {
    const QString n = name();
    if (n.isEmpty()) {
        QMessageBox::warning(this, windowTitle(), tr("Give the smart playlist a name."));
        m_name->setFocus();
        return;
    }
    if (uniquePlaylistName(n, m_takenNames) != n) {
        QMessageBox::warning(this, windowTitle(),
                             tr("There's already a playlist called “%1”. Choose another name.").arg(n));
        m_name->setText(uniquePlaylistName(n, m_takenNames));
        m_name->setFocus();
        m_name->selectAll();
        return;
    }
    for (const SmartRuleRow* row : m_rows) {
        const SmartRule rule = row->rule();
        if (isTextField(rule.field) && rule.text.isEmpty() &&
            (rule.op == SmartOp::Contains || rule.op == SmartOp::StartsWith || rule.op == SmartOp::EndsWith ||
             rule.op == SmartOp::DoesNotContain)) {
            QMessageBox::warning(this, windowTitle(),
                                 tr("The “%1” rule needs some text.").arg(fieldName(rule.field)));
            return;
        }
    }
    QDialog::accept();
}

}  // namespace mampod
