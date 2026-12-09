#pragma once

#include <QPalette>

namespace mampod::Theme {

QPalette palette(bool dark, const QColor& accent);
QColor albumPanel(const QPalette& palette);

}  // namespace mampod::Theme
