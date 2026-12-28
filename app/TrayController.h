#pragma once

#include <QObject>
#include <QString>

#include "HoldWorker.h"
#include "ddc/DdcMonitor.h"

class QAction;
class QActionGroup;
class QLabel;
class QMenu;
class QSlider;
class QSystemTrayIcon;
class QTimer;
class QWidget;

// Иконка в трее, меню и запись яркости/контраста через DDC/CI.
class TrayController : public QObject
{
    Q_OBJECT
public:
    explicit TrayController(QObject *parent = nullptr);
    ~TrayController() override;

private:
    struct Feature
    {
        QString settingsKey; // ключ QSettings с целевым значением
        QString title;       // подпись в меню
        quint8 code = 0;     // VCP-код
        QSlider *slider = nullptr;
        QLabel *label = nullptr;
        QTimer *timer = nullptr;
        quint32 maximum = 100;
        bool available = false;
    };

    void setupFeature(Feature &feature, const QString &settingsKey, const QString &title, quint8 code);
    void buildTray();
    QAction *createSliderRow(Feature &feature);
    void readInitialState();
    void onSliderMoved(Feature &feature);
    void writeFeature(Feature &feature);
    void refreshTooltip();
    void showDdcError(const QString &text);
    void syncHoldTargets();
    void applyHoldSetting(bool enabled);

    DdcMonitor m_monitor;
    HoldWorker *m_holdWorker = nullptr;
    Feature m_brightness;
    Feature m_contrast;
    QSystemTrayIcon *m_trayIcon = nullptr;
    QMenu *m_menu = nullptr;
    QAction *m_statusAction = nullptr;
    QAction *m_holdAction = nullptr;
    QMenu *m_holdIntervalMenu = nullptr;
    QActionGroup *m_holdIntervalGroup = nullptr;
    QAction *m_autoApplyAction = nullptr;
};
