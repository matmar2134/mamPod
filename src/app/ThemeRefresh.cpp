#include "app/ThemeRefresh.h"

#include <QApplication>
#include <QEvent>
#include <QList>
#include <QPointer>
#include <QTimer>
#include <QWidget>

namespace mampod {

namespace {

// Qt announces a new application palette to the application object and to
// top-level windows, but not to child widgets whose palette a style sheet
// pinned. One filter on the application re-applies every registered sheet.
class ThemeFollower : public QObject {
public:
    static ThemeFollower& instance() {
        static auto* follower = new ThemeFollower;
        return *follower;
    }

    void add(QWidget* widget) {
        prune();
        m_widgets.append(widget);
    }

    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == qApp && event->type() == QEvent::ApplicationPaletteChange && !m_pending) {
            m_pending = true;
            QTimer::singleShot(0, this, [this] {
                m_pending = false;
                prune();
                const auto widgets = m_widgets;
                for (const auto& widget : widgets) {
                    if (!widget) continue;
                    const QString sheet = widget->styleSheet();
                    widget->setStyleSheet(QString());
                    widget->setPalette(QPalette());  // inherit the new palette again
                    widget->setStyleSheet(sheet);
                }
            });
        }
        return QObject::eventFilter(watched, event);
    }

private:
    ThemeFollower() : QObject(qApp) { qApp->installEventFilter(this); }

    void prune() {
        m_widgets.removeIf([](const QPointer<QWidget>& widget) { return widget.isNull(); });
    }

    QList<QPointer<QWidget>> m_widgets;
    bool m_pending = false;
};

}  // namespace

void followThemeChanges(QWidget* widget) {
    if (widget && qApp) ThemeFollower::instance().add(widget);
}

}  // namespace mampod
