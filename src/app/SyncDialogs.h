#pragma once

#include "library/SyncPlan.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QListWidget;
class QRadioButton;

namespace mampod {

class SyncSettingsDialog : public QDialog {
    Q_OBJECT
public:
    SyncSettingsDialog(const QString& deviceName, const IpodSnapshot& library, const SyncSettings& settings,
                       QWidget* parent = nullptr);
    SyncSettings settings() const;

private:
    QRadioButton* m_everything;
    QRadioButton* m_selected;
    QCheckBox* m_removeUnknown;
    QCheckBox* m_syncOnConnect;
    QCheckBox* m_convertLosslessToAac;
    QComboBox* m_losslessAacBitrate;
    QListWidget* m_playlists;
    QListWidget* m_artists;
    QListWidget* m_albums;
    QListWidget* m_genres;
};

class SyncPreviewDialog : public QDialog {
    Q_OBJECT
public:
    enum { OpenSettings = QDialog::Accepted + 1 };
    SyncPreviewDialog(const IpodSnapshot& library, const IpodSnapshot& ipod, const SyncPlan& plan,
                      QWidget* parent = nullptr);
};

class SyncSummaryDialog : public QDialog {
    Q_OBJECT
public:
    enum { Review = QDialog::Accepted + 1 };
    SyncSummaryDialog(const QString& deviceName, const SyncPlan& plan, QWidget* parent = nullptr);
};

}  // namespace mampod
