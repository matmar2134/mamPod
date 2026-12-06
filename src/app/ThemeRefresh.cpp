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

    void add(QWidget* widget, std::function<void()> rebuild) {
        prune();
        m_widgets.append({widget, std::move(rebuild)});
    }

    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == qApp && event->type() == QEvent::ApplicationPaletteChange && !m_pending) {
            m_pending = true;
            QTimer::singleShot(0, this, [this] {
                m_pending = false;
                prune();
                for (const Entry& entry : std::as_const(m_widgets)) {
                    QWidget* widget = entry.widget;
                    const QString sheet = widget->styleSheet();
                    widget->setStyleSheet(QString());
                    widget->setPalette(QPalette());  // inherit the new palette again
                    if (entry.rebuild) entry.rebuild();
                    else widget->setStyleSheet(sheet);
                }
            });
        }
        return QObject::eventFilter(watched, event);
    }

private:
    ThemeFollower() : QObject(qApp) { qApp->installEventFilter(this); }

    struct Entry {
        QPointer<QWidget> widget;
        std::function<void()> rebuild;
    };
    void prune() {
        m_widgets.removeIf([](const Entry& entry) { return entry.widget.isNull(); });
    }

    QList<Entry> m_widgets;
    bool m_pending = false;
};

}  // namespace

void followThemeChanges(QWidget* widget, std::function<void()> rebuild) {
    if (widget && qApp) ThemeFollower::instance().add(widget, std::move(rebuild));
}

}  // namespace mampod
