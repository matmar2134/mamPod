#pragma once

#include "library/SmartRules.h"
#include "library/Track.h"

#include <QDialog>
#include <QList>
#include <QPair>
#include <QStringList>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QSpinBox;
class QTimer;
class QVBoxLayout;

namespace mampod {

class SmartRuleRow;

// Creates or edits a smart playlist: a name, rules, a limit and live updating.
class SmartPlaylistDialog : public QDialog {
    Q_OBJECT
public:
    struct PlaylistChoice {
        quint64 id = 0;
        QString name;
    };

    // `playlists` are the playlists a Playlist rule may refer to (not this
    // one). `takenNames` are the other playlists' names, which this one can't use.
    SmartPlaylistDialog(const QString& title, const QString& name, const SmartRules& rules,
                        const QList<PlaylistChoice>& playlists, const QStringList& takenNames,
                        QWidget* parent = nullptr);

    QString name() const;
    SmartRules rules() const;

    // Display names, shared with the rest of the UI.
    static QString fieldName(SmartField field);
    static QString opName(SmartField field, SmartOp op);

    // Shows how many of these songs the rules match, updated as they change.
    void setPreviewLibrary(SnapshotPtr snapshot);
    int matchingSongs() const;  // -1 without a preview library

    // For tests.
    int ruleCount() const { return static_cast<int>(m_rows.size()); }
    SmartRuleRow* rowAt(int index) const { return m_rows.value(index); }
    SmartRuleRow* addRule(const SmartRule& rule);
    void removeRule(SmartRuleRow* row);

    void accept() override;

private:
    void updateState();
    void updateCount();

    QList<PlaylistChoice> m_playlists;
    QStringList m_takenNames;
    QLineEdit* m_name;
    QComboBox* m_match;
    QVBoxLayout* m_rulesLayout;
    QList<SmartRuleRow*> m_rows;
    QCheckBox* m_limit;
    QSpinBox* m_limitValue;
    QComboBox* m_limitType;
    QComboBox* m_limitSort;
    QCheckBox* m_liveUpdate;
    QLabel* m_hint;
    QLabel* m_count;
    QTimer* m_countTimer;
    SnapshotPtr m_preview;
};

}  // namespace mampod
