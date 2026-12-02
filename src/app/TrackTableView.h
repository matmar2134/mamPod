#pragma once

#include <QTableView>

namespace mampod {

// The song table. Dragging songs shows a small label ("8 songs") beside the
// pointer instead of Qt's picture of every selected row, which covered the
// window, and was drawn without transparency over Remote Desktop.
class TrackTableView : public QTableView {
    Q_OBJECT
public:
    using QTableView::QTableView;

    // The label shown while dragging: the song's title for one song, or
    // "N songs" for several.
    static QString dragLabel(int songCount, const QString& firstTitle);
    QPixmap dragPixmap(const QString& label) const;

protected:
    void startDrag(Qt::DropActions supportedActions) override;
};

}  // namespace mampod
