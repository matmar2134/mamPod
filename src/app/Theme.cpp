#include "app/Theme.h"

#include "app/ThemeRefresh.h"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QDialog>
#include <QLabel>
#include <QStyle>
#include <QTabBar>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace mampod::Theme {
namespace {

double luminance(const QColor& color) {
    const auto linear = [](double value) {
        return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * linear(color.redF()) + 0.7152 * linear(color.greenF()) + 0.0722 * linear(color.blueF());
}

double contrast(const QColor& a, const QColor& b) {
    const auto [low, high] = std::minmax({luminance(a), luminance(b)});
    return (high + 0.05) / (low + 0.05);
}

QColor readableAccent(const QColor& accent, const QColor& surface, const QColor& text) {
    if (contrast(accent, surface) >= 4.5) return accent;
    // Keep the accent hue and move toward the theme's text color until it is readable.
    for (int step = 1; step <= 20; ++step) {
        const double blend = step / 20.0;
        const auto mix = [blend](double a, double b) { return a + (b - a) * blend; };
        const QColor color = QColor::fromRgbF(mix(accent.redF(), text.redF()), mix(accent.greenF(), text.greenF()),
                                             mix(accent.blueF(), text.blueF()));
        if (contrast(color, surface) >= 4.5) return color;
    }
    return text;
}

}  // namespace

QPalette palette(bool dark, const QColor& requestedAccent) {
    const QColor window(dark ? 0x242424 : 0xf1f1f1);
    const QColor base(dark ? 0x1d1d1d : 0xffffff);
    const QColor alternate(dark ? 0x292929 : 0xf4f4f4);
    const QColor button(dark ? 0x303030 : 0xeaeaea);
    const QColor text(dark ? 0xf1f1f1 : 0x191919);
    const QColor secondary(dark ? 0xb7b7b7 : 0x575757);
    QColor accent = requestedAccent.isValid() ? requestedAccent.toRgb() : QColor(0x2f7cf6);
    accent.setAlpha(255);
    const QColor onAccent = contrast(accent, Qt::white) > contrast(accent, Qt::black) ? Qt::white : Qt::black;
    const QColor link = readableAccent(accent, button, text);

    QPalette result;
    result.setColor(QPalette::Window, window);
    result.setColor(QPalette::WindowText, text);
    result.setColor(QPalette::Base, base);
    result.setColor(QPalette::AlternateBase, alternate);
    result.setColor(QPalette::Text, text);
    result.setColor(QPalette::PlaceholderText, secondary);
    result.setColor(QPalette::Button, button);
    result.setColor(QPalette::ButtonText, text);
    result.setColor(QPalette::Light, QColor(dark ? 0x565656 : 0xffffff));
    result.setColor(QPalette::Midlight, QColor(dark ? 0x404040 : 0xe1e1e1));
    result.setColor(QPalette::Mid, QColor(dark ? 0x696969 : 0x9b9b9b));
    result.setColor(QPalette::Dark, QColor(dark ? 0x141414 : 0x777777));
    result.setColor(QPalette::Shadow, QColor(dark ? 0x0a0a0a : 0x444444));
    result.setColor(QPalette::BrightText, Qt::white);
    result.setColor(QPalette::Highlight, accent);
    result.setColor(QPalette::Accent, accent);
    result.setColor(QPalette::HighlightedText, onAccent);
    result.setColor(QPalette::Link, link);
    result.setColor(QPalette::LinkVisited, readableAccent(QColor(0x8e5bd9), button, text));
    result.setColor(QPalette::ToolTipBase, button);
    result.setColor(QPalette::ToolTipText, text);

    for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText, QPalette::Link,
                            QPalette::LinkVisited, QPalette::ToolTipText}) {
        result.setColor(QPalette::Disabled, role, secondary);
    }
    result.setColor(QPalette::Disabled, QPalette::Highlight, QColor(dark ? 0x595959 : 0xc2c2c2));
    result.setColor(QPalette::Disabled, QPalette::Accent, result.color(QPalette::Disabled, QPalette::Highlight));
    result.setColor(QPalette::Disabled, QPalette::HighlightedText, text);
    return result;
}

QColor albumPanel(const QPalette& palette) {
    return palette.color(QPalette::AlternateBase);
}

void style(QWidget& root) {
    static const QString sheet = QStringLiteral(R"(
        QWidget[mampodSurface="card"] {
            background: palette(base); border: 1px solid palette(midlight); border-radius: %1px;
        }
        QWidget[mampodSurface="sidebar"], QListWidget[mampodSidebar="true"] { background: palette(window); }
        QListWidget[mampodSidebar="true"]::item { border-radius: %1px; padding: 0 4px; }
        QListWidget[mampodSidebar="true"]::item:hover { background: palette(midlight); }
        QListWidget[mampodSidebar="true"]::item:selected { background: palette(highlight); color: palette(highlighted-text); }
        QWidget[mampodSurface="transport"], QFrame[mampodSurface="nowPlaying"] {
            background: palette(window); border-top: 1px solid palette(midlight);
        }
        QToolBar#mainToolbar {
            background: palette(window); border: none; border-bottom: 1px solid palette(midlight);
            padding: 5px %2px; spacing: 4px;
        }
        QToolBar#mainToolbar > QToolButton {
            border: 1px solid transparent; border-radius: %1px; padding: 5px 8px;
        }
        QToolBar#mainToolbar > QToolButton:hover, QToolBar#mainToolbar > QToolButton:pressed {
            background: palette(midlight);
        }
        QToolBar#mainToolbar > QToolButton:focus { border-color: palette(link); }
        QLineEdit[mampodField="true"], QLineEdit#searchField {
            background: palette(base); border: 1px solid palette(mid); border-radius: %1px; padding: 5px 9px;
        }
        QLineEdit#searchField { border-radius: 14px; }
        QLineEdit[mampodField="true"]:focus, QLineEdit#searchField:focus { border-color: palette(link); }
        QPushButton[mampodButton], QToolButton[mampodButton="primary"], QToolButton[mampodButton="secondary"] {
            background: palette(button); color: palette(button-text); border: 1px solid palette(mid);
            border-radius: %1px; padding: 5px %2px;
        }
        QPushButton[mampodButton="pill"], QPushButton[mampodButton="primaryPill"], QLabel#onDeviceBadge {
            border-radius: 12px; padding: 4px %2px;
        }
        QLabel#onDeviceBadge { background: palette(button); color: palette(button-text); }
        QPushButton[mampodButton="quiet"] { background: transparent; border-color: transparent; color: palette(link); }
        QPushButton[mampodButton]:hover, QToolButton[mampodButton="secondary"]:hover { background: palette(midlight); }
        QPushButton[mampodButton]:focus, QToolButton[mampodButton]:focus { border-color: palette(link); }
        QPushButton[mampodButton="primary"], QToolButton[mampodButton="primary"],
        QPushButton[mampodButton="primaryPill"], QToolButton[mampodButton="transport"] {
            background: palette(highlight); color: palette(highlighted-text); border: 1px solid transparent;
            font-weight: bold;
        }
        QToolButton[mampodButton="transport"] { border-radius: %3px; }
        QPushButton[mampodButton="primary"]:hover, QPushButton[mampodButton="primaryPill"]:hover,
        QToolButton[mampodButton="primary"]:hover, QToolButton[mampodButton="transport"]:hover {
            background: palette(highlight); border-color: palette(highlighted-text);
        }
        QPushButton[mampodButton]:disabled, QToolButton[mampodButton="primary"]:disabled,
        QToolButton[mampodButton="secondary"]:disabled, QToolButton[mampodButton="transport"]:disabled {
            background: palette(window); color: palette(placeholder-text); border-color: palette(midlight);
        }
        QToolButton[mampodButton="quiet"] {
            background: transparent; border: 1px solid transparent; border-radius: %1px;
        }
        QToolButton[mampodButton="quiet"]:hover, QToolButton[mampodButton="quiet"]:checked {
            background: palette(midlight);
        }
        QToolButton[mampodButton="quiet"]:focus { border-color: palette(link); }
        QTabBar[mampodTabs="true"]::tab {
            background: palette(button); color: palette(button-text); border-radius: %1px;
            padding: 6px %2px; margin: 1px 3px 1px 0;
        }
        QTabBar[mampodTabs="true"]::tab:hover { background: palette(midlight); }
        QTabBar[mampodTabs="true"]::tab:selected { background: palette(highlight); color: palette(highlighted-text); }
        QTabBar[mampodTabs="true"]::tab:disabled { background: palette(window); color: palette(placeholder-text); }
        QListWidget#albumTracks { background: transparent; }
        QAbstractItemView[mampodList="true"] {
            background: palette(base); alternate-background-color: palette(alternate-base);
            border: 1px solid palette(midlight); border-radius: %1px;
        }
        QAbstractItemView[mampodList="true"]:focus { border-color: palette(link); }
        QAbstractItemView[mampodList="true"] QHeaderView::section {
            background: palette(window); color: palette(window-text); padding: 6px;
            border: none; border-bottom: 1px solid palette(midlight); font-weight: bold;
        }
        QTreeWidget[mampodList="true"]::item, QListWidget[mampodList="true"]::item { padding: 4px 3px; }
    )").arg(radius).arg(gap).arg(transportSize / 2);
    root.setStyleSheet(sheet);
    followThemeChanges(&root);
}

void surface(QWidget& widget, Surface role) {
    switch (role) {
    case Surface::Card: widget.setProperty("mampodSurface", "card"); break;
    case Surface::Sidebar: widget.setProperty("mampodSurface", "sidebar"); break;
    case Surface::Transport: widget.setProperty("mampodSurface", "transport"); break;
    case Surface::NowPlaying: widget.setProperty("mampodSurface", "nowPlaying"); break;
    }
    widget.setAttribute(Qt::WA_StyledBackground);
}

void button(QAbstractButton& widget, Button role) {
    QString value;
    switch (role) {
    case Button::Primary: value = QStringLiteral("primary"); break;
    case Button::PrimaryPill: value = QStringLiteral("primaryPill"); break;
    case Button::Secondary: value = QStringLiteral("secondary"); break;
    case Button::Pill: value = QStringLiteral("pill"); break;
    case Button::Quiet: value = QStringLiteral("quiet"); break;
    case Button::Transport: value = QStringLiteral("transport"); break;
    }
    if (widget.property("mampodButton").toString() == value) return;
    widget.setProperty("mampodButton", value);
    if (widget.testAttribute(Qt::WA_WState_Polished)) {
        widget.style()->unpolish(&widget);
        widget.style()->polish(&widget);
        widget.updateGeometry();
        widget.update();
    }
}

void text(QLabel& label, Text role) {
    if (role == Text::Secondary) {
        label.setForegroundRole(QPalette::PlaceholderText);
        return;
    }
    auto font = label.font();
    const int increase = role == Text::Title ? 8 : 2;
    if (font.pointSizeF() > 0) font.setPointSizeF(font.pointSizeF() + increase);
    else font.setPixelSize(font.pixelSize() + increase);
    font.setBold(true);
    label.setFont(font);
}

QLabel* label(const QString& title, Text role, QWidget* parent) {
    auto* label = new QLabel(title, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    text(*label, role);
    return label;
}

void list(QAbstractItemView& view) {
    view.setProperty("mampodList", true);
    view.setAlternatingRowColors(true);
}

void tabs(QTabBar& bar) {
    bar.setProperty("mampodTabs", true);
    bar.setExpanding(false);
}

void spacing(QLayout& layout, int margin, int between) {
    layout.setContentsMargins(margin, margin, margin, margin);
    layout.setSpacing(between);
}

QVBoxLayout* card(QWidget& parent, const QString& title) {
    auto* widget = new QWidget(&parent);
    surface(*widget, Surface::Card);
    auto* layout = new QVBoxLayout(widget);
    spacing(*layout, padding, smallGap);
    if (!title.isEmpty()) layout->addWidget(label(title, Text::Section, widget));
    return layout;
}

QVBoxLayout* dialogLayout(QDialog& dialog, const QString& title, const QString& detail) {
    style(dialog);
    auto* layout = new QVBoxLayout(&dialog);
    spacing(*layout, pageMargin);
    auto* heading = new QVBoxLayout;
    spacing(*heading, 0, smallGap);
    heading->addWidget(label(title, Text::Title, &dialog));
    if (!detail.isEmpty()) heading->addWidget(label(detail, Text::Secondary, &dialog));
    layout->addLayout(heading);
    return layout;
}

}  // namespace mampod::Theme
