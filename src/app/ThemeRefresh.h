#pragma once

class QWidget;

namespace mampod {

// Qt resolves palette(...) in a style sheet once, when the sheet is applied,
// and pins the widget's colours. Register the root of a palette-based sheet
// so it follows later theme and accent changes.
void followThemeChanges(QWidget* widget);

}  // namespace mampod
