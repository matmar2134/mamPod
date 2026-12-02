#pragma once

#include "library/Track.h"

#include <QWidget>

class QFormLayout;
class QAction;
class QLabel;
class QProgressBar;

namespace mampod {

// Compact summary of the connected iPod: name, model, firmware, capacity.
class DeviceInfoPanel : public QWidget {
    Q_OBJECT
public:
    explicit DeviceInfoPanel(QWidget* parent = nullptr);

    void setDevice(const DeviceInfo& info, int trackCount);
    void clear();
    void addSyncSettingsAction(QAction* action);

private:
    QLabel* m_name;
    QLabel* m_model;
    QLabel* m_details;
    QProgressBar* m_usage;
    QLabel* m_usageText;
};

}  // namespace mampod
