#include <QApplication>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QSettings>
#include <QSystemTrayIcon>

#include "TrayController.h"

namespace {

// Переносим сохранённые настройки из старого имени приложения (MonitorBrightness),
// чтобы после переименования не потерять целевые значения и автоприменение.
void migrateLegacySettings()
{
    QSettings current;
    QSettings legacy(QSettings::NativeFormat, QSettings::UserScope,
                     QStringLiteral("MonitorBrightness"), QStringLiteral("MonitorBrightness"));
    const QStringList keys = {
        QStringLiteral("target/brightness"),
        QStringLiteral("target/contrast"),
        QStringLiteral("target/redGain"),
        QStringLiteral("target/greenGain"),
        QStringLiteral("target/blueGain"),
        QStringLiteral("autoApply"),
    };
    bool changed = false;
    for (const QString &key : keys) {
        if (legacy.contains(key) && !current.contains(key)) {
            current.setValue(key, legacy.value(key));
            changed = true;
        }
    }
    if (changed)
        current.sync();
}

} // namespace

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("BrightPerch"));
    QCoreApplication::setApplicationName(QStringLiteral("BrightPerch"));
    QGuiApplication::setApplicationDisplayName(QStringLiteral("BrightPerch"));
    app.setQuitOnLastWindowClosed(false);

    migrateLegacySettings();

    if (!QSystemTrayIcon::isSystemTrayAvailable())
        return 1;

    TrayController controller;
    return app.exec();
}
