#include "TrayController.h"

#include <QAction>
#include <QActionGroup>
#include <QCoreApplication>
#include <QCursor>
#include <QIcon>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QRadialGradient>
#include <QSettings>
#include <QSignalBlocker>
#include <QSlider>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>
#include <QWidgetAction>

#include <utility>

namespace {

QIcon makeTrayIcon()
{
    QPixmap pixmap(64, 64);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);

    // Корпус монитора и подставка.
    painter.setBrush(QColor(38, 43, 52));
    painter.drawRoundedRect(QRectF(4, 8, 56, 38), 6, 6);
    painter.drawRoundedRect(QRectF(26, 46, 12, 8), 2, 2);
    painter.drawRoundedRect(QRectF(16, 54, 32, 5), 2.5, 2.5);

    // Солнце на экране.
    QRadialGradient gradient(QPointF(32, 27), 14);
    gradient.setColorAt(0.0, QColor(255, 244, 170));
    gradient.setColorAt(0.6, QColor(255, 200, 60));
    gradient.setColorAt(1.0, QColor(230, 140, 20));
    painter.setBrush(gradient);
    painter.drawEllipse(QPointF(32, 27), 11, 11);

    return QIcon(pixmap);
}

} // namespace

TrayController::TrayController(QObject *parent)
    : QObject(parent)
{
    m_holdWorker = new HoldWorker(this);
    setupFeature(m_brightness, QStringLiteral("target/brightness"), QStringLiteral("Яркость"), 0x10);
    setupFeature(m_contrast, QStringLiteral("target/contrast"), QStringLiteral("Контраст"), 0x12);

    buildTray();
    readInitialState();
}

TrayController::~TrayController()
{
    m_holdWorker->stopHold();
    if (m_trayIcon)
        m_trayIcon->hide();
    delete m_menu;
    m_menu = nullptr;
}

void TrayController::setupFeature(Feature &feature, const QString &settingsKey, const QString &title, quint8 code)
{
    feature.settingsKey = settingsKey;
    feature.title = title;
    feature.code = code;

    // Запись с задержкой, чтобы не слать DDC/CI-команду на каждый шаг ползунка.
    feature.timer = new QTimer(this);
    feature.timer->setSingleShot(true);
    feature.timer->setInterval(200);
    connect(feature.timer, &QTimer::timeout, this, [this, &feature]() { writeFeature(feature); });
}

void TrayController::buildTray()
{
    m_trayIcon = new QSystemTrayIcon(makeTrayIcon(), this);
    m_menu = new QMenu();

    m_statusAction = m_menu->addAction(QString());
    m_statusAction->setEnabled(false);
    m_statusAction->setVisible(false);

    m_menu->addAction(createSliderRow(m_brightness));
    m_menu->addAction(createSliderRow(m_contrast));
    m_menu->addSeparator();

    // Периодическая перезапись яркости: обход сброса прошивкой в пресетах (например, Кино),
    // где DDC/CI-чтение возвращает записанное значение, а реальная картинка откатывается.
    // Контраст не удерживается: он сохраняется без перезаписи.
    m_holdAction = m_menu->addAction(QStringLiteral("Удерживать яркость (обходить сброс пресета)"));
    m_holdAction->setCheckable(true);
    connect(m_holdAction, &QAction::toggled, this, [this](bool checked) {
        QSettings().setValue(QStringLiteral("hold"), checked);
        applyHoldSetting(checked);
    });

    m_holdIntervalMenu = m_menu->addMenu(QStringLiteral("Период удержания"));
    m_holdIntervalGroup = new QActionGroup(this);
    m_holdIntervalGroup->setExclusive(true);
    for (int ms : {250, 500, 1000, 2000}) {
        QAction *action = m_holdIntervalMenu->addAction(QStringLiteral("%1 с").arg(ms / 1000.0, 0, 'g', 2));
        action->setCheckable(true);
        action->setData(ms);
        m_holdIntervalGroup->addAction(action);
        connect(action, &QAction::triggered, this, [this, ms]() {
            QSettings().setValue(QStringLiteral("holdIntervalMs"), ms);
            m_holdWorker->setIntervalMs(ms);
        });
    }

    m_autoApplyAction = m_menu->addAction(QStringLiteral("Применять сохранённые значения при запуске"));
    m_autoApplyAction->setCheckable(true);
    connect(m_autoApplyAction, &QAction::toggled, this, [](bool checked) {
        QSettings().setValue(QStringLiteral("autoApply"), checked);
    });

    QAction *quitAction = m_menu->addAction(QStringLiteral("Выход"));
    connect(quitAction, &QAction::triggered, qApp, &QCoreApplication::quit);

    m_trayIcon->setContextMenu(m_menu);
    connect(m_trayIcon, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger)
            m_menu->popup(QCursor::pos());
    });

    m_trayIcon->show();
}

QAction *TrayController::createSliderRow(Feature &feature)
{
    auto *row = new QWidget(m_menu);
    auto *layout = new QVBoxLayout(row);
    layout->setContentsMargins(12, 4, 12, 6);
    layout->setSpacing(4);

    auto *label = new QLabel(QStringLiteral("%1: —").arg(feature.title), row);
    auto *slider = new QSlider(Qt::Horizontal, row);
    slider->setMinimumWidth(180);
    slider->setRange(0, 100);

    layout->addWidget(label);
    layout->addWidget(slider);

    feature.label = label;
    feature.slider = slider;

    connect(slider, &QSlider::valueChanged, this, [this, &feature](int value) {
        feature.label->setText(QStringLiteral("%1: %2").arg(feature.title).arg(value));
        onSliderMoved(feature);
    });

    auto *action = new QWidgetAction(m_menu);
    action->setDefaultWidget(row);
    return action;
}

void TrayController::readInitialState()
{
    QSettings settings;
    const bool autoApply = settings.value(QStringLiteral("autoApply"), true).toBool();
    {
        QSignalBlocker blocker(m_autoApplyAction);
        m_autoApplyAction->setChecked(autoApply);
    }

    QString error;
    if (!m_monitor.open(&error)) {
        for (Feature *feature : {&m_brightness, &m_contrast}) {
            feature->available = false;
            feature->slider->setEnabled(false);
            feature->label->setText(QStringLiteral("%1: —").arg(feature->title));
        }
        m_statusAction->setText(QStringLiteral("DDC/CI недоступен: %1").arg(error));
        m_statusAction->setVisible(true);
        m_trayIcon->setToolTip(QStringLiteral("MonitorBrightness — монитор не найден"));
        m_holdAction->setEnabled(false);
        m_holdIntervalMenu->setEnabled(false);
        return;
    }

    for (Feature *feature : {&m_brightness, &m_contrast}) {
        quint32 current = 0;
        quint32 maximum = 0;
        if (!m_monitor.getVcp(feature->code, &current, &maximum) || maximum == 0) {
            feature->available = false;
            feature->slider->setEnabled(false);
            feature->label->setText(QStringLiteral("%1: —").arg(feature->title));
            continue;
        }

        // Автоприменение при старте: сохранённое целевое значение записывается в монитор,
        // если отличается от текущего. При выключенной опции показываем текущее состояние.
        if (autoApply && settings.contains(feature->settingsKey)) {
            const int saved = settings.value(feature->settingsKey).toInt();
            const quint32 target = static_cast<quint32>(qBound(0, saved, static_cast<int>(maximum)));
            if (target != current) {
                if (m_monitor.setVcp(feature->code, target)) {
                    quint32 readBack = 0;
                    quint32 readMax = 0;
                    if (m_monitor.getVcp(feature->code, &readBack, &readMax) && readMax > 0) {
                        current = readBack;
                        maximum = readMax;
                    } else {
                        current = target;
                    }
                } else {
                    showDdcError(QStringLiteral("Не удалось применить сохранённое значение: %1").arg(feature->title));
                }
            }
        }

        feature->available = true;
        feature->maximum = maximum;
        {
            QSignalBlocker blocker(feature->slider);
            feature->slider->setRange(0, static_cast<int>(maximum));
            feature->slider->setValue(static_cast<int>(current));
        }
        feature->label->setText(QStringLiteral("%1: %2").arg(feature->title).arg(current));
    }

    // Восстановление режима удержания и периода, если они были сохранены.
    const int holdIntervalMs = settings.value(QStringLiteral("holdIntervalMs"), 500).toInt();
    m_holdWorker->setIntervalMs(holdIntervalMs);
    for (QAction *action : m_holdIntervalGroup->actions())
        action->setChecked(action->data().toInt() == holdIntervalMs);

    const bool holdEnabled = settings.value(QStringLiteral("hold"), false).toBool();
    {
        QSignalBlocker blocker(m_holdAction);
        m_holdAction->setChecked(holdEnabled);
    }
    if (holdEnabled)
        applyHoldSetting(true);

    refreshTooltip();
}

void TrayController::applyHoldSetting(bool enabled)
{
    if (!enabled) {
        m_holdWorker->stopHold();
        refreshTooltip();
        return;
    }
    if (!m_monitor.isOpen())
        return;
    syncHoldTargets();
    refreshTooltip();
}

void TrayController::syncHoldTargets()
{
    if (!m_monitor.isOpen())
        return;
    if (!m_brightness.available || !m_brightness.slider) {
        m_holdWorker->stopHold();
        return;
    }
    m_holdWorker->startHold(m_brightness.slider->value());
}

void TrayController::onSliderMoved(Feature &feature)
{
    if (!feature.available)
        return;
    feature.timer->start();
}

void TrayController::writeFeature(Feature &feature)
{
    if (!feature.available || !feature.slider)
        return;

    const int value = feature.slider->value();
    if (!m_monitor.setVcp(feature.code, static_cast<quint32>(value))) {
        showDdcError(QStringLiteral("Не удалось записать: %1 = %2").arg(feature.title).arg(value));
        return;
    }

    // Readback: показываем фактическое значение монитора.
    // В режиме удержания readback может вернуть значение, которое прошивка
    // на самом деле не применила, поэтому доверяем записанному значению.
    int actual = value;
    if (!m_holdWorker->isHolding()) {
        quint32 current = 0;
        quint32 maximum = 0;
        if (m_monitor.getVcp(feature.code, &current, &maximum) && maximum > 0)
            actual = static_cast<int>(current);
    }

    {
        QSignalBlocker blocker(feature.slider);
        feature.slider->setValue(actual);
    }
    feature.label->setText(QStringLiteral("%1: %2").arg(feature.title).arg(actual));
    QSettings().setValue(feature.settingsKey, actual);
    if (m_holdWorker->isHolding())
        syncHoldTargets();
    refreshTooltip();
}

void TrayController::refreshTooltip()
{
    QStringList parts;
    if (m_brightness.available && m_brightness.slider)
        parts << QStringLiteral("Яркость: %1").arg(m_brightness.slider->value());
    if (m_contrast.available && m_contrast.slider)
        parts << QStringLiteral("Контраст: %1").arg(m_contrast.slider->value());
    if (parts.isEmpty()) {
        m_trayIcon->setToolTip(QStringLiteral("MonitorBrightness"));
        return;
    }
    if (m_holdWorker->isHolding())
        parts << QStringLiteral("Удержание: вкл");
    m_trayIcon->setToolTip(parts.join(QLatin1Char('\n')));
}

void TrayController::showDdcError(const QString &text)
{
    if (m_trayIcon)
        m_trayIcon->showMessage(QStringLiteral("MonitorBrightness"), text, QSystemTrayIcon::Warning, 4000);
}
