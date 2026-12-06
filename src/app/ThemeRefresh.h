#pragma once

#include <functional>

class QWidget;

namespace mampod {

// Qt resolves palette(...) in a style sheet once, when the sheet is applied,
// and pins the widget's colours. Call this for any widget whose style sheet
// uses palette(...) so it follows later theme and accent changes. A widget
// that builds its sheet in code passes `rebuild`, which runs instead of
// re-applying the old sheet (after the widget's palette is reset).
void followThemeChanges(QWidget* widget, std::function<void()> rebuild = {});

}  // namespace mampod
