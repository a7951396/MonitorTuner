#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QGuiApplication>
#include <QLocalServer>
#include <QLockFile>
#include <QLocalSocket>
#include <QSettings>
#include <QSystemTrayIcon>
#include <QTimer>

#include "AppInfo.h"
#include "TrayController.h"

namespace {

// Переносим сохранённые настройки из старых имён приложения, чтобы после
// переименования не потерять целевые значения, автоприменение и выбор монитора.
void migrateLegacySettings()
{
    QSettings current;
    const QStringList keys = {
        QStringLiteral("target/brightness"),
        QStringLiteral("target/contrast"),
        QStringLiteral("target/redGain"),
        QStringLiteral("target/greenGain"),
        QStringLiteral("target/blueGain"),
        QStringLiteral("targetPercent/brightness"),
        QStringLiteral("targetPercent/contrast"),
        QStringLiteral("targetPercent/redGain"),
        QStringLiteral("targetPercent/greenGain"),
        QStringLiteral("targetPercent/blueGain"),
        QStringLiteral("autoApply"),
        QStringLiteral("monitor/key"),
    };
    const QList<QPair<QString, QString>> legacyApps = {
        qMakePair(QStringLiteral("MonitorBrightness"), QStringLiteral("MonitorBrightness")),
        qMakePair(QStringLiteral("BrightPerch"), QStringLiteral("BrightPerch")),
    };
    bool changed = false;
    for (const auto &legacyApp : legacyApps) {
        if (legacyApp.first == appName() && legacyApp.second == appName())
            continue;
        QSettings legacy(QSettings::NativeFormat, QSettings::UserScope, legacyApp.first, legacyApp.second);
        for (const QString &key : keys) {
            if (legacy.contains(key) && !current.contains(key)) {
                current.setValue(key, legacy.value(key));
                changed = true;
            }
        }
    }
    if (changed)
        current.sync();
}

// Переносим автозапуск из старых имён программы в текущее имя и убираем
// устаревшие записи, чтобы при входе в Windows не запускался старый exe.
void migrateLegacyAutostart()
{
    QSettings run(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"),
                  QSettings::NativeFormat);
    const QStringList legacyNames = {
        QStringLiteral("MonitorBrightness"),
        QStringLiteral("BrightPerch"),
    };
    bool changed = false;
    for (const QString &legacyName : legacyNames) {
        if (legacyName == appName() || !run.contains(legacyName))
            continue;
        if (!run.contains(appName())) {
            const QString path = QLatin1Char('"')
                                 + QDir::toNativeSeparators(QCoreApplication::applicationFilePath())
                                 + QLatin1Char('"') + QStringLiteral(" --autostart");
            run.setValue(appName(), path);
        }
        run.remove(legacyName);
        changed = true;
    }
    if (changed)
        run.sync();
}

} // namespace

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(appName());
    QCoreApplication::setApplicationName(appName());
    QGuiApplication::setApplicationDisplayName(appName());
    app.setQuitOnLastWindowClosed(false);

    migrateLegacySettings();
    migrateLegacyAutostart();

    if (!QSystemTrayIcon::isSystemTrayAvailable())
        return 1;

    // Один экземпляр: повторный запуск просто показывает панель уже работающей программы.
    const QString serverName = appName() + QStringLiteral("-single-instance");
    QLockFile singleInstanceLock(QDir::tempPath() + QLatin1Char('/') + serverName + QStringLiteral(".lock"));
    singleInstanceLock.setStaleLockTime(0);
    if (!singleInstanceLock.tryLock(0)) {
        QLocalSocket socket;
        socket.connectToServer(serverName);
        if (socket.waitForConnected(400)) {
            socket.write("show");
            socket.flush();
            socket.waitForBytesWritten(400);
        }
        return 0;
    }

    QLocalServer server;
    if (!server.listen(serverName)) {
        // Имя pipe могло остаться от аварийно завершённого экземпляра — пробуем пересоздать.
        QLocalServer::removeServer(serverName);
        server.listen(serverName);
    }

    TrayController controller;
    QObject::connect(&server, &QLocalServer::newConnection, &controller, [&server, &controller]() {
        while (QLocalSocket *socket = server.nextPendingConnection()) {
            QObject::connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            if (socket->waitForReadyRead(300) && socket->readAll().contains("show"))
                controller.showPanel();
        }
    });

    // При любом запуске (включая автозапуск Windows) программа стартует свёрнутой
    // в трей; панель открывается кликом по иконке трея или повторным запуском exe.
    // Флаг --show оставлен для явного открытия панели (диагностика и автотесты).
    const QStringList args = QCoreApplication::arguments();
    if (args.contains(QStringLiteral("--show")))
        QTimer::singleShot(0, &controller, &TrayController::showPanel);
    return app.exec();
}
