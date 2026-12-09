#include "app/Theme.h"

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
    const QColor accent = requestedAccent.isValid() ? requestedAccent.toRgb() : QColor(0x2f7cf6);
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

}  // namespace mampod::Theme
