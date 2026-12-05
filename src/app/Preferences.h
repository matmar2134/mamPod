#pragma once

#include "device/ChangeSet.h"

#include <QColor>
#include <QDialog>

class QCheckBox;
class QSpinBox;
class QComboBox;

namespace mampod {

enum class ThemeMode { System, Light, Dark };

// Persistent user settings (stored with QSettings).
struct Preferences {
    ThemeMode theme = ThemeMode::System;
    QString accent;                // color name, empty = system default
    AddOptions addOptions;
    bool checkForUpdatesAutomatically = true;

    static Preferences load();
    void save() const;

    // Applies the theme and accent color to the running application.
    void applyTheme() const;
    static QList<QPair<QString, QColor>> accentChoices();
};

class PreferencesDialog : public QDialog {
    Q_OBJECT
public:
    explicit PreferencesDialog(QWidget* parent = nullptr);
    Preferences preferences() const;

private:
    QComboBox* m_theme;
    QComboBox* m_accent;
    QComboBox* m_lossless;
    QComboBox* m_bitrate;
    QComboBox* m_cache;
    QCheckBox* m_skipDuplicates;
    QCheckBox* m_soundCheck;
    QSpinBox* m_threads;
    QCheckBox* m_checkForUpdates;
};

}  // namespace mampod
