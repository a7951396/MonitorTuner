#include "TrayController.h"

#include <QAction>
#include <QCoreApplication>
#include <QCursor>
#include <QDir>
#include <QFont>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QList>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QRadialGradient>
#include <QScreen>
#include <QSettings>
#include <QSignalBlocker>
#include <QSlider>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>
#include <QWidgetAction>

#include <functional>
#include <utility>

namespace {

const QString kProgramName = QStringLiteral("BrightPerch");

// Ползунок с перехватом средней кнопки мыши: сброс на значение по умолчанию.
class ResetSlider : public QSlider
{
public:
    explicit ResetSlider(QWidget *parent = nullptr)
        : QSlider(Qt::Horizontal, parent)
    {
    }

    std::function<void()> onReset;

protected:
    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::MiddleButton) {
            if (onReset)
                onReset();
            event->accept();
            return;
        }
        QSlider::mousePressEvent(event);
    }
};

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
    setupFeature(m_brightness, QStringLiteral("target/brightness"), QStringLiteral("Яркость"), 0x10, 50);
    setupFeature(m_contrast, QStringLiteral("target/contrast"), QStringLiteral("Контраст"), 0x12, 50);
    // RGB-gain (MCCS 0x16/0x18/0x1A): доступная через DDC/CI цветокоррекция.
    // Скрытые параметры пресета «Кино» (гамма, оттенок, насыщенность) по VCP не отдаются.
    setupFeature(m_redGain, QStringLiteral("target/redGain"), QStringLiteral("Красный (усиление)"), 0x16, 100);
    setupFeature(m_greenGain, QStringLiteral("target/greenGain"), QStringLiteral("Зелёный (усиление)"), 0x18, 100);
    setupFeature(m_blueGain, QStringLiteral("target/blueGain"), QStringLiteral("Синий (усиление)"), 0x1A, 100);

    buildTray();
    readInitialState();
}

TrayController::~TrayController()
{
    if (m_trayIcon)
        m_trayIcon->hide();
    delete m_menu;
    m_menu = nullptr;
}

void TrayController::setupFeature(Feature &feature, const QString &settingsKey, const QString &title, quint8 code,
                                  int defaultValue)
{
    feature.settingsKey = settingsKey;
    feature.title = title;
    feature.code = code;
    feature.defaultValue = defaultValue;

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
    m_menu->setWindowFlags(m_menu->windowFlags() | Qt::WindowStaysOnTopHint);
    QFont menuFont = m_menu->font();
    menuFont.setPointSize(11);
    m_menu->setFont(menuFont);

    m_statusAction = m_menu->addAction(QString());
    m_statusAction->setEnabled(false);
    m_statusAction->setVisible(false);

    m_menu->addAction(createSliderRow(m_brightness));
    m_menu->addAction(createSliderRow(m_contrast));
    m_menu->addSeparator();
    m_menu->addAction(createSliderRow(m_redGain));
    m_menu->addAction(createSliderRow(m_greenGain));
    m_menu->addAction(createSliderRow(m_blueGain));

    // Цветовые пресеты (RGB-gain). Значения — приближённые множители под
    // цветовую температуру; точная калибровка конкретной панели без колориметра
    // невозможна, поэтому пресеты лишь задают стартовый баланс для подстройки.
    m_presetsMenu = m_menu->addMenu(QStringLiteral("Цветовые пресеты (RGB)"));
    m_presetsMenu->setFont(menuFont);
    m_activePresetAction = m_presetsMenu->addAction(QStringLiteral("Текущий: —"));
    m_activePresetAction->setEnabled(false);
    m_presetsMenu->addSeparator();

    struct RgbPreset
    {
        const char *name;
        int red;
        int green;
        int blue;
    };
    static const RgbPreset presets[] = {
        {"Нейтральный (6500K)", 100, 100, 92},
        {"Кино (мягкий тёплый)", 100, 99, 88},
        {"Тёплый (5500K)", 100, 97, 84},
        {"Очень тёплый (4500K)", 100, 94, 76},
        {"Ночной (3500K)", 100, 90, 66},
        {"Холодный (7500K)", 97, 99, 100},
    };
    for (const RgbPreset &preset : presets) {
        QAction *action = m_presetsMenu->addAction(QString::fromUtf8(preset.name));
        action->setCheckable(true);
        const int red = preset.red;
        const int green = preset.green;
        const int blue = preset.blue;
        connect(action, &QAction::triggered, this, [this, red, green, blue]() { applyRgbPreset(red, green, blue); });
        m_rgbPresetActions.append(RgbPresetAction{action, red, green, blue});
    }
    m_presetsMenu->addSeparator();
    QAction *resetAllAction = m_presetsMenu->addAction(QStringLiteral("Сбросить все значения"));
    connect(resetAllAction, &QAction::triggered, this, [this]() {
        for (Feature *feature : {&m_brightness, &m_contrast, &m_redGain, &m_greenGain, &m_blueGain})
            resetFeature(*feature);
    });

    m_menu->addSeparator();

    m_autoApplyAction = m_menu->addAction(QStringLiteral("Применять сохранённые значения при запуске"));
    m_autoApplyAction->setCheckable(true);
    connect(m_autoApplyAction, &QAction::toggled, this, [](bool checked) {
        QSettings().setValue(QStringLiteral("autoApply"), checked);
    });

    m_autostartAction = m_menu->addAction(QStringLiteral("Запускать при входе в Windows"));
    m_autostartAction->setCheckable(true);
    connect(m_autostartAction, &QAction::toggled, this, [this](bool checked) { setAutostartEnabled(checked); });

    QAction *quitAction = m_menu->addAction(QStringLiteral("Выход"));
    connect(quitAction, &QAction::triggered, qApp, &QCoreApplication::quit);

    m_trayIcon->setContextMenu(m_menu);
    connect(m_trayIcon, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger)
            showTrayMenu();
    });

    m_trayIcon->show();
}

QAction *TrayController::createSliderRow(Feature &feature)
{
    auto *row = new QWidget(m_menu);
    auto *layout = new QVBoxLayout(row);
    layout->setContentsMargins(14, 6, 14, 8);
    layout->setSpacing(6);

    auto *label = new QLabel(QStringLiteral("%1: —").arg(feature.title), row);
    auto *resetButton = new QToolButton(row);
    resetButton->setText(QStringLiteral("Сброс"));
    resetButton->setAutoRaise(true);
    resetButton->setMinimumSize(88, 32);
    QFont buttonFont = resetButton->font();
    buttonFont.setPointSize(10);
    resetButton->setFont(buttonFont);
    resetButton->setToolTip(QStringLiteral("Сбросить на значение по умолчанию (или средняя кнопка мыши по шкале)"));

    auto *header = new QHBoxLayout();
    header->setContentsMargins(0, 0, 0, 0);
    header->addWidget(label);
    header->addStretch();
    header->addWidget(resetButton);

    auto *slider = new ResetSlider(row);
    slider->setMinimumWidth(300);
    slider->setRange(0, 100);
    slider->setToolTip(QStringLiteral("Средняя кнопка мыши — сбросить на значение по умолчанию"));
    // Крупный бегунок и широкая область захвата (32×32 px), чтобы не приходилось
    // прицеливаться; высота ползунка 40 px.
    slider->setStyleSheet(QStringLiteral(
        "QSlider { min-height: 40px; }"
        "QSlider::groove:horizontal { height: 12px; border-radius: 6px; background: #5a606b; }"
        "QSlider::sub-page:horizontal { background: #3d7eff; border-radius: 6px; }"
        "QSlider::handle:horizontal { width: 32px; height: 32px; margin: -10px 0; border-radius: 16px; "
        "background: #ffffff; border: 2px solid #2f6fdc; }"
        "QSlider::handle:horizontal:hover { background: #e8f0ff; }"
        "QSlider::handle:horizontal:pressed { background: #cfe0ff; }"
        "QSlider::handle:horizontal:disabled { background: #999999; border-color: #666666; }"));

    layout->addLayout(header);
    layout->addWidget(slider);

    feature.label = label;
    feature.resetButton = resetButton;
    feature.slider = slider;

    slider->onReset = [this, &feature]() { resetFeature(feature); };
    connect(resetButton, &QToolButton::clicked, this, [this, &feature]() { resetFeature(feature); });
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
    loadAutostartSetting();

    const QList<Feature *> features = {&m_brightness, &m_contrast, &m_redGain, &m_greenGain, &m_blueGain};

    QString error;
    if (!m_monitor.open(&error)) {
        for (Feature *feature : features) {
            feature->available = false;
            feature->slider->setEnabled(false);
            feature->resetButton->setEnabled(false);
            feature->label->setText(QStringLiteral("%1: —").arg(feature->title));
        }
        m_statusAction->setText(QStringLiteral("DDC/CI недоступен: %1").arg(error));
        m_statusAction->setVisible(true);
        m_trayIcon->setToolTip(kProgramName + QStringLiteral(" — монитор не найден"));
        updateRgbPresetIndicators();
        return;
    }

    for (Feature *feature : features) {
        quint32 current = 0;
        quint32 maximum = 0;
        if (!m_monitor.getVcp(feature->code, &current, &maximum) || maximum == 0) {
            feature->available = false;
            feature->slider->setEnabled(false);
            feature->resetButton->setEnabled(false);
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

    updateRgbPresetIndicators();
    refreshTooltip();
}

void TrayController::onSliderMoved(Feature &feature)
{
    if (!feature.available)
        return;
    feature.timer->start();
    updateRgbPresetIndicators();
}

void TrayController::resetFeature(Feature &feature)
{
    if (!feature.available || !feature.slider)
        return;
    const int target = qBound(0, feature.defaultValue, static_cast<int>(feature.maximum));
    {
        QSignalBlocker blocker(feature.slider);
        feature.slider->setValue(target);
    }
    feature.label->setText(QStringLiteral("%1: %2").arg(feature.title).arg(target));
    feature.timer->start();
    updateRgbPresetIndicators();
}

void TrayController::applyRgbPreset(int red, int green, int blue)
{
    const struct
    {
        Feature *feature;
        int value;
    } targets[] = {{&m_redGain, red}, {&m_greenGain, green}, {&m_blueGain, blue}};
    for (const auto &target : targets) {
        Feature &feature = *target.feature;
        if (!feature.available || !feature.slider)
            continue;
        const int value = qBound(0, target.value, static_cast<int>(feature.maximum));
        {
            QSignalBlocker blocker(feature.slider);
            feature.slider->setValue(value);
        }
        feature.label->setText(QStringLiteral("%1: %2").arg(feature.title).arg(value));
        feature.timer->start();
    }
    updateRgbPresetIndicators();
}

void TrayController::updateRgbPresetIndicators()
{
    if (!m_activePresetAction)
        return;

    const bool rgbAvailable = m_redGain.available && m_greenGain.available && m_blueGain.available
                              && m_redGain.slider && m_greenGain.slider && m_blueGain.slider;
    if (!rgbAvailable) {
        for (const RgbPresetAction &preset : m_rgbPresetActions) {
            QSignalBlocker blocker(preset.action);
            preset.action->setChecked(false);
        }
        m_activePresetAction->setText(QStringLiteral("Текущий: —"));
        return;
    }

    const int r = m_redGain.slider->value();
    const int g = m_greenGain.slider->value();
    const int b = m_blueGain.slider->value();
    QString activeName = QStringLiteral("Пользовательский");
    for (const RgbPresetAction &preset : m_rgbPresetActions) {
        const bool matches = (r == preset.red && g == preset.green && b == preset.blue);
        {
            QSignalBlocker blocker(preset.action);
            preset.action->setChecked(matches);
        }
        if (matches)
            activeName = preset.action->text();
    }
    m_activePresetAction->setText(QStringLiteral("Текущий: %1").arg(activeName));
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
    int actual = value;
    quint32 current = 0;
    quint32 maximum = 0;
    if (m_monitor.getVcp(feature.code, &current, &maximum) && maximum > 0)
        actual = static_cast<int>(current);

    {
        QSignalBlocker blocker(feature.slider);
        feature.slider->setValue(actual);
    }
    feature.label->setText(QStringLiteral("%1: %2").arg(feature.title).arg(actual));
    QSettings().setValue(feature.settingsKey, actual);
    updateRgbPresetIndicators();
    refreshTooltip();
}

void TrayController::showTrayMenu()
{
    if (!m_menu)
        return;

    m_menu->ensurePolished();
    const QSize hint = m_menu->sizeHint();
    const QPoint cursorPos = QCursor::pos();
    QScreen *screen = QGuiApplication::screenAt(cursorPos);
    if (!screen)
        screen = QGuiApplication::primaryScreen();

    if (screen) {
        // Не даём меню уйти за панель задач: позиционируем в пределах
        // availableGeometry (рабочая область без панели задач) и при нехватке
        // места снизу открываем меню над курсором.
        const QRect available = screen->availableGeometry();
        int x = cursorPos.x();
        int y = cursorPos.y();
        if (x + hint.width() > available.right() + 1)
            x = available.right() - hint.width() + 1;
        if (x < available.left())
            x = available.left();
        if (y + hint.height() > available.bottom() + 1)
            y = cursorPos.y() - hint.height() - 4;
        if (y < available.top())
            y = available.top();
        m_menu->popup(QPoint(x, y));
    } else {
        m_menu->popup(cursorPos);
    }
    m_menu->raise();
    m_menu->activateWindow();
}

void TrayController::refreshTooltip()
{
    QStringList parts;
    parts << kProgramName;
    if (m_brightness.available && m_brightness.slider)
        parts << QStringLiteral("Яркость: %1").arg(m_brightness.slider->value());
    if (m_contrast.available && m_contrast.slider)
        parts << QStringLiteral("Контраст: %1").arg(m_contrast.slider->value());
    if (m_redGain.available && m_greenGain.available && m_blueGain.available)
        parts << QStringLiteral("RGB: %1/%2/%3")
                     .arg(m_redGain.slider->value())
                     .arg(m_greenGain.slider->value())
                     .arg(m_blueGain.slider->value());
    m_trayIcon->setToolTip(parts.join(QLatin1Char('\n')));
}

void TrayController::loadAutostartSetting()
{
    if (!m_autostartAction)
        return;
    QSettings run(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"),
                  QSettings::NativeFormat);
    const bool enabled = run.contains(kProgramName);
    {
        QSignalBlocker blocker(m_autostartAction);
        m_autostartAction->setChecked(enabled);
    }
    // Если автозапуск включён, обновляем путь на текущее расположение exe
    // (полезно, если папку с программой перенесли).
    if (enabled) {
        const QString expected = QLatin1Char('"') + QDir::toNativeSeparators(QCoreApplication::applicationFilePath())
                                 + QLatin1Char('"');
        if (run.value(kProgramName).toString() != expected)
            run.setValue(kProgramName, expected);
    }
}

void TrayController::setAutostartEnabled(bool enabled)
{
    QSettings run(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"),
                  QSettings::NativeFormat);
    if (enabled) {
        const QString path = QLatin1Char('"') + QDir::toNativeSeparators(QCoreApplication::applicationFilePath())
                             + QLatin1Char('"');
        run.setValue(kProgramName, path);
    } else {
        run.remove(kProgramName);
    }
    run.sync();
}

void TrayController::showDdcError(const QString &text)
{
    if (m_trayIcon)
        m_trayIcon->showMessage(kProgramName, text, QSystemTrayIcon::Warning, 4000);
}
