#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QVector>

#include "ddc/DdcMonitor.h"

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QRadioButton;
class QSlider;
class QSystemTrayIcon;
class QTimer;
class QToolButton;
class QWidget;

// Иконка в трее, всплывающая панель и запись яркости/контраста/RGB-gain через DDC/CI.
class TrayController : public QObject
{
    Q_OBJECT
public:
    explicit TrayController(QObject *parent = nullptr);
    ~TrayController() override;

    void showPanel();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    struct Feature
    {
        QString settingsKey;    // старый ключ QSettings с абсолютным целевым значением
        QString percentKey;     // ключ QSettings с целевым значением в процентах от максимума
        QString title;          // подпись в панели
        quint8 code = 0;        // VCP-код
        int defaultPercent = 50; // значение сброса в процентах от максимума монитора
        QSlider *slider = nullptr;
        QLabel *label = nullptr;
        QToolButton *resetButton = nullptr;
        QTimer *timer = nullptr;
        quint32 maximum = 100;
        bool available = false;
    };

    struct RgbPreset
    {
        QString name;
        int redPercent = 100;
        int greenPercent = 100;
        int bluePercent = 100;
        QRadioButton *button = nullptr;
    };

    void setupFeature(Feature &feature, const QString &settingsKey, const QString &title, quint8 code,
                      int defaultPercent);
    void buildPanel();
    void buildTray();
    QWidget *createSliderRow(Feature &feature);
    void readInitialState();
    void loadMonitorState();
    void onSliderMoved(Feature &feature);
    void resetFeature(Feature &feature);
    void resetAllFeatures();
    void applyRgbPreset(const RgbPreset &preset);
    void writeFeature(Feature &feature);
    void updateRgbPresetIndicators();
    void setPresetControlsEnabled(bool enabled);
    int defaultFor(const Feature &feature) const;
    void hidePanel();
    void togglePanel();
    void loadAutostartSetting();
    void setAutostartEnabled(bool enabled);
    void refreshTooltip();
    void showDdcError(const QString &text);

    DdcMonitor m_monitor;
    Feature m_brightness;
    Feature m_contrast;
    Feature m_redGain;
    Feature m_greenGain;
    Feature m_blueGain;
    QSystemTrayIcon *m_trayIcon = nullptr;
    QWidget *m_panel = nullptr;
    QWidget *m_panelContent = nullptr;
    QLabel *m_statusLabel = nullptr;
    QWidget *m_monitorRow = nullptr;
    QComboBox *m_monitorCombo = nullptr;
    QVector<QString> m_monitorKeys;
    QButtonGroup *m_presetGroup = nullptr;
    QRadioButton *m_customPresetButton = nullptr;
    QVector<RgbPreset> m_rgbPresets;
    QCheckBox *m_autoApplyCheck = nullptr;
    QCheckBox *m_autostartCheck = nullptr;
    QTimer *m_panelVisibilityTimer = nullptr;
    QElapsedTimer m_lastPanelHide;
};
