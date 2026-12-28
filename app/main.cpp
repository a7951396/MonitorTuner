#include <QApplication>
#include <QCoreApplication>
#include <QSystemTrayIcon>

#include "TrayController.h"

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("MonitorBrightness"));
    QCoreApplication::setApplicationName(QStringLiteral("MonitorBrightness"));
    app.setQuitOnLastWindowClosed(false);

    if (!QSystemTrayIcon::isSystemTrayAvailable())
        return 1;

    TrayController controller;
    return app.exec();
}
