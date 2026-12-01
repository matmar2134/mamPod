#include "app/MainWindow.h"

#include <QApplication>

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("mamPod"));
    QApplication::setApplicationVersion(QStringLiteral(MAMPOD_VERSION));
    QApplication::setOrganizationName(QStringLiteral("mamPod"));
    QApplication::setStyle(QStringLiteral("fusion"));

    mampod::MainWindow window;
    window.show();

    // Optional: mamPod.exe <folder> opens an iPod or a copied iPod_Control folder.
    const QStringList args = QApplication::arguments();
    if (args.size() > 1) window.openPath(args.at(1));
    return QApplication::exec();
}
