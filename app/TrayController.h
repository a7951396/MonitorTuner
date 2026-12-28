#pragma once

#include <QObject>
#include <QString>

#include "ddc/DdcMonitor.h"

class QAction;
class QLabel;
class QMenu;
class QSlider;
class QSystemTrayIcon;
class QTimer;
class QToolButton;
class QWidget;

// Иконка в трее, меню и запись яркости/контраста/RGB-gain через DDC/CI.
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
        int defaultValue = 0; // значение сброса (средняя кнопка / кнопка «Сброс»)
        QSlider *slider = nullptr;
        QLabel *label = nullptr;
        QToolButton *resetButton = nullptr;
        QTimer *timer = nullptr;
        quint32 maximum = 100;
        bool available = false;
    };

    void setupFeature(Feature &feature, const QString &settingsKey, const QString &title, quint8 code,
                      int defaultValue);
    void buildTray();
    QAction *createSliderRow(Feature &feature);
    void readInitialState();
    void onSliderMoved(Feature &feature);
    void resetFeature(Feature &feature);
    void applyRgbPreset(int red, int green, int blue);
    void writeFeature(Feature &feature);
    void refreshTooltip();
    void showDdcError(const QString &text);

    DdcMonitor m_monitor;
    Feature m_brightness;
    Feature m_contrast;
    Feature m_redGain;
    Feature m_greenGain;
    Feature m_blueGain;
    QSystemTrayIcon *m_trayIcon = nullptr;
    QMenu *m_menu = nullptr;
    QAction *m_statusAction = nullptr;
    QAction *m_autoApplyAction = nullptr;
};
