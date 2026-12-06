#pragma once

#include <QIcon>

class QPalette;

namespace mampod {

// Simple line icons drawn at runtime in the palette's text colour, so they
// match the sidebar's icons and stay readable in light and dark themes.
enum class LineIcon { Reload, Eject, Add, Sync, Search, Previous, Play, Pause, Next, Volume, Shuffle, Repeat, RepeatOne, Queue };

// `size` is the logical icon size. The disabled state is a faded copy.
QIcon lineIcon(LineIcon icon, const QPalette& palette, int size = 16);

// The glyph alone, in `color`, for custom painting (e.g. on an accent button).
QPixmap lineIconPixmap(LineIcon icon, const QColor& color, int size, qreal dpr);

}  // namespace mampod
