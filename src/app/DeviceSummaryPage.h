#pragma once

#include "library/SyncPlan.h"

#include <QWidget>

class QAction;
class QCheckBox;
class QComboBox;
class QLabel;

namespace mampod {

class DeviceSummaryPage : public QWidget {
    Q_OBJECT
public:
    explicit DeviceSummaryPage(QAction* sync, QAction* settings, QAction* eject,
                               const QList<QAction*>& backups, const QList<QAction*>& maintenance,
                               QWidget* parent = nullptr);
    void setDevice(const IpodSnapshot& snapshot);
    void setOptions(const SyncSettings& settings);
    void clearOptions();
    void setOptionsAvailable(bool available);
    void setSoundCheck(bool enabled);

Q_SIGNALS:
    void conversionChanged(bool convert, int bitrate);
    void soundCheckChanged(bool enabled);
    void voiceOverChanged(bool enabled);

private:
    QLabel* m_name;
    QLabel* m_model;
    QList<QLabel*> m_facts;
    QLabel* m_syncMode;
    QCheckBox* m_conversion;
    QComboBox* m_bitrate;
    QCheckBox* m_soundCheck;
    QWidget* m_voiceOverOptions;
    QCheckBox* m_voiceOver;
    class StorageBar;
    StorageBar* m_capacity;
    QLabel* m_capacityText;
    QWidget* m_legend;
    QList<QLabel*> m_storageLabels;
    bool m_settingsLoaded = false;
};

}  // namespace mampod
