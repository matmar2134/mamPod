#pragma once

#include <QPalette>

class QAbstractButton;
class QAbstractItemView;
class QDialog;
class QLabel;
class QLayout;
class QTabBar;
class QVBoxLayout;
class QWidget;

namespace mampod::Theme {

inline constexpr int smallGap = 6;
inline constexpr int gap = 12;
inline constexpr int padding = 16;
inline constexpr int pageMargin = 22;
inline constexpr int radius = 8;
inline constexpr int transportSize = 34;

enum class Text { Title, Section, Secondary };
enum class Button { Primary, PrimaryPill, Secondary, Pill, Quiet, Transport };
enum class Surface { Card, Sidebar, Transport, NowPlaying };

QPalette palette(bool dark, const QColor& accent);
QColor albumPanel(const QPalette& palette);

void style(QWidget& root);
void surface(QWidget& widget, Surface role);
void button(QAbstractButton& widget, Button role);
void text(QLabel& label, Text role);
QLabel* label(const QString& title, Text role, QWidget* parent = nullptr);
void list(QAbstractItemView& view);
void tabs(QTabBar& bar);
void spacing(QLayout& layout, int margin = padding, int between = gap);
QVBoxLayout* card(QWidget& parent, const QString& title = {});
QVBoxLayout* dialogLayout(QDialog& dialog, const QString& title, const QString& detail = {});

}  // namespace mampod::Theme
