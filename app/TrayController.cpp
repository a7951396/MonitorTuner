#include "TrayController.h"

#include "AppInfo.h"

#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QCursor>
#include <QDir>
#include <QEvent>
#include <QFont>
#include <QFrame>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QList>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPushButton>
#include <QRadialGradient>
#include <QRadioButton>
#include <QScreen>
#include <QScrollArea>
#include <QSettings>
#include <QSignalBlocker>
#include <QSlider>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>

#include <functional>
#include <utility>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

const QString kProgramName = appName();

int valueFromPercent(double percent, quint32 maximum)
{
    if (maximum == 0)
        return 0;
    return qBound(0, qRound(percent * static_cast<double>(maximum) / 100.0), static_cast<int>(maximum));
}

int percentOfMax(int percent, quint32 maximum)
{
    return valueFromPercent(percent, maximum);
}

double percentFromValue(int value, quint32 maximum)
{
    if (maximum == 0)
        return 0.0;
    return qBound(0.0, static_cast<double>(value) * 100.0 / static_cast<double>(maximum), 100.0);
}

// Всплывающая панель управления: отдельное окно-панель вместо QMenu,
// чтобы корректно скрываться при переключении на другое окно/меню «Пуск»
// и не оставаться за панелью задач.
class ControlPanel : public QWidget
{
public:
    explicit ControlPanel(QWidget *parent = nullptr)
        : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint)
    {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_DeleteOnClose, false);
        setObjectName(QStringLiteral("controlPanel"));
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF bounds = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        QPainterPath path;
        path.addRoundedRect(bounds, 12, 12);
        painter.fillPath(path, QColor(38, 42, 49, 248));
        painter.setPen(QPen(QColor(86, 96, 112), 1));
        painter.drawPath(path);
    }

    void keyPressEvent(QKeyEvent *event) override
    {
        if (event->key() == Qt::Key_Escape) {
            hide();
            event->accept();
            return;
        }
        QWidget::keyPressEvent(event);
    }
};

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

// Принудительно выводит панель на передний план и даёт ей фокус.
// Нужно, чтобы панель гарантированно получала фокус при открытии из трея,
// а при переключении на другое окно/меню «Пуск» — скрывалась по потере фокуса.
void activatePanelWindow(QWidget *panel)
{
#ifdef Q_OS_WIN
    HWND hwnd = reinterpret_cast<HWND>(panel->winId());
    HWND foreground = GetForegroundWindow();
    const DWORD foregroundThread = foreground ? GetWindowThreadProcessId(foreground, nullptr) : 0;
    const DWORD currentThread = GetCurrentThreadId();
    bool attached = false;
    if (foregroundThread && foregroundThread != currentThread)
        attached = AttachThreadInput(currentThread, foregroundThread, TRUE) != FALSE;

    ShowWindow(hwnd, SW_SHOW);
    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    BringWindowToTop(hwnd);
    SetForegroundWindow(hwnd);
    SetFocus(hwnd);

    if (attached)
        AttachThreadInput(currentThread, foregroundThread, FALSE);
#else
    panel->raise();
    panel->activateWindow();
#endif
}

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
    // Скрытые параметры пресетов (гамма, оттенок, насыщенность) по VCP обычно не отдаются.
    setupFeature(m_redGain, QStringLiteral("target/redGain"), QStringLiteral("Красный (усиление)"), 0x16, 100);
    setupFeature(m_greenGain, QStringLiteral("target/greenGain"), QStringLiteral("Зелёный (усиление)"), 0x18, 100);
    setupFeature(m_blueGain, QStringLiteral("target/blueGain"), QStringLiteral("Синий (усиление)"), 0x1A, 100);

    buildPanel();
    buildTray();
    readInitialState();
}

TrayController::~TrayController()
{
    if (m_trayIcon)
        m_trayIcon->hide();
    delete m_panel;
    m_panel = nullptr;
}

void TrayController::setupFeature(Feature &feature, const QString &settingsKey, const QString &title, quint8 code,
                                  int defaultPercent)
{
    feature.settingsKey = settingsKey;
    feature.percentKey = QStringLiteral("targetPercent/%1").arg(settingsKey.section(QLatin1Char('/'), -1));
    feature.title = title;
    feature.code = code;
    feature.defaultPercent = defaultPercent;

    // Запись с задержкой, чтобы не слать DDC/CI-команду на каждый шаг ползунка.
    feature.timer = new QTimer(this);
    feature.timer->setSingleShot(true);
    feature.timer->setInterval(200);
    connect(feature.timer, &QTimer::timeout, this, [this, &feature]() { writeFeature(feature); });
}

void TrayController::buildPanel()
{
    m_panel = new ControlPanel();
    m_panel->setFixedWidth(430);
    m_panel->installEventFilter(this);
    m_panel->setStyleSheet(QStringLiteral(
        "QLabel { color: #e8ecf2; }"
        "QToolButton { color: #e8ecf2; background: transparent; border: none; border-radius: 6px; }"
        "QToolButton:hover { background: #3a404a; }"
        "QPushButton { color: #e8ecf2; background: #3a404a; border: 1px solid #566070; border-radius: 6px; "
        "padding: 6px 12px; }"
        "QPushButton:hover { background: #48505d; }"
        "QPushButton:disabled { color: #8a94a6; background: #30353d; border-color: #454c59; }"
        "QRadioButton, QCheckBox { color: #e8ecf2; spacing: 8px; }"
        "QRadioButton:disabled { color: #8a94a6; }"
        "QComboBox { color: #e8ecf2; background: #3a404a; border: 1px solid #566070; border-radius: 6px; "
        "padding: 4px 8px; min-height: 28px; }"
        "QComboBox QAbstractItemView { color: #e8ecf2; background: #2b2f36; selection-background-color: #3d7eff; }"
        "QFrame#separator { color: #454c59; }"
        "QScrollArea#panelScroll { background: transparent; border: none; }"
        "QScrollArea#panelScroll > QWidget > QWidget { background: transparent; }"
        "QWidget#panelContent { background: transparent; }"
        "QScrollBar:vertical { background: #2b2f36; width: 10px; margin: 2px; border-radius: 5px; }"
        "QScrollBar::handle:vertical { background: #566070; min-height: 30px; border-radius: 4px; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; }"));

    auto *outerLayout = new QVBoxLayout(m_panel);
    outerLayout->setContentsMargins(0, 0, 0, 0);
    outerLayout->setSpacing(0);

    auto *scrollArea = new QScrollArea(m_panel);
    scrollArea->setObjectName(QStringLiteral("panelScroll"));
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);
    scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scrollArea->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scrollArea->viewport()->setAutoFillBackground(false);
    outerLayout->addWidget(scrollArea);

    auto *content = new QWidget(scrollArea);
    content->setObjectName(QStringLiteral("panelContent"));
    m_panelContent = content;
    auto *layout = new QVBoxLayout(content);
    layout->setContentsMargins(16, 14, 16, 14);
    layout->setSpacing(8);
    scrollArea->setWidget(content);

    auto *header = new QHBoxLayout();
    auto *title = new QLabel(kProgramName, m_panel);
    QFont titleFont = title->font();
    titleFont.setPointSize(13);
    titleFont.setBold(true);
    title->setFont(titleFont);
    auto *closeButton = new QToolButton(m_panel);
    closeButton->setText(QStringLiteral("✕"));
    closeButton->setFixedSize(32, 32);
    closeButton->setToolTip(QStringLiteral("Закрыть (Esc)"));
    QFont closeFont = closeButton->font();
    closeFont.setPointSize(12);
    closeButton->setFont(closeFont);
    connect(closeButton, &QToolButton::clicked, this, [this]() { hidePanel(); });
    header->addWidget(title);
    header->addStretch();
    header->addWidget(closeButton);
    layout->addLayout(header);

    m_statusLabel = new QLabel(m_panel);
    m_statusLabel->setWordWrap(true);
    m_statusLabel->setStyleSheet(QStringLiteral("QLabel { color: #ff9a9a; }"));
    m_statusLabel->setVisible(false);
    layout->addWidget(m_statusLabel);

    // Выбор монитора показывается только если к DDC/CI отвечают несколько мониторов.
    m_monitorRow = new QWidget(m_panel);
    auto *monitorLayout = new QHBoxLayout(m_monitorRow);
    monitorLayout->setContentsMargins(0, 0, 0, 0);
    monitorLayout->setSpacing(8);
    auto *monitorLabel = new QLabel(QStringLiteral("Монитор:"), m_monitorRow);
    m_monitorCombo = new QComboBox(m_monitorRow);
    m_monitorCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    monitorLayout->addWidget(monitorLabel);
    monitorLayout->addWidget(m_monitorCombo, 1);
    connect(m_monitorCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int index) {
        if (index < 0 || index >= m_monitorKeys.size())
            return;
        const QString key = m_monitorKeys.at(index);
        if (m_monitor.isOpen() && m_monitor.key() == key)
            return;
        QSettings().setValue(QStringLiteral("monitor/key"), key);
        loadMonitorState();
    });
    m_monitorRow->setVisible(false);
    layout->addWidget(m_monitorRow);

    layout->addWidget(createSliderRow(m_brightness));
    layout->addWidget(createSliderRow(m_contrast));

    auto addSeparator = [this, layout]() {
        auto *line = new QFrame(m_panel);
        line->setObjectName(QStringLiteral("separator"));
        line->setFrameShape(QFrame::HLine);
        line->setFixedHeight(1);
        layout->addWidget(line);
    };

    addSeparator();

    layout->addWidget(createSliderRow(m_redGain));
    layout->addWidget(createSliderRow(m_greenGain));
    layout->addWidget(createSliderRow(m_blueGain));

    addSeparator();

    auto *presetsTitle = new QLabel(QStringLiteral("Цветовой пресет (RGB)"), m_panel);
    QFont presetsFont = presetsTitle->font();
    presetsFont.setPointSize(11);
    presetsFont.setBold(true);
    presetsTitle->setFont(presetsFont);
    layout->addWidget(presetsTitle);

    m_presetGroup = new QButtonGroup(this);
    m_presetGroup->setExclusive(true);
    auto *presetGrid = new QGridLayout();
    presetGrid->setHorizontalSpacing(18);
    presetGrid->setVerticalSpacing(6);

    m_customPresetButton = new QRadioButton(QStringLiteral("Пользовательский"), m_panel);
    m_presetGroup->addButton(m_customPresetButton);
    connect(m_customPresetButton, &QRadioButton::clicked, this, [this]() { updateRgbPresetIndicators(); });
    presetGrid->addWidget(m_customPresetButton, 0, 0, 1, 2);

    struct PresetDefinition
    {
        const char *name;
        int red;
        int green;
        int blue;
    };
    static const PresetDefinition presetDefinitions[] = {
        {"Нейтральный (6500K)", 100, 100, 92},
        {"Кино (мягкий тёплый)", 100, 99, 88},
        {"Тёплый (5500K)", 100, 97, 84},
        {"Очень тёплый (4500K)", 100, 94, 76},
        {"Ночной (3500K)", 100, 90, 66},
        {"Холодный (7500K)", 97, 99, 100},
    };
    int presetIndex = 0;
    for (const PresetDefinition &definition : presetDefinitions) {
        RgbPreset preset;
        preset.name = QString::fromUtf8(definition.name);
        preset.redPercent = definition.red;
        preset.greenPercent = definition.green;
        preset.bluePercent = definition.blue;
        preset.button = new QRadioButton(preset.name, m_panel);
        m_presetGroup->addButton(preset.button);
        m_rgbPresets.append(preset);
        const int index = presetIndex++;
        connect(preset.button, &QRadioButton::clicked, this, [this, index]() { applyRgbPreset(m_rgbPresets.at(index)); });
        presetGrid->addWidget(preset.button, 1 + index / 2, index % 2);
    }
    layout->addLayout(presetGrid);

    auto *resetAllButton = new QPushButton(QStringLiteral("Сбросить все значения"), m_panel);
    resetAllButton->setMinimumHeight(36);
    connect(resetAllButton, &QPushButton::clicked, this, [this]() { resetAllFeatures(); });
    layout->addWidget(resetAllButton);

    addSeparator();

    m_autoApplyCheck = new QCheckBox(QStringLiteral("Применять сохранённые значения при запуске"), m_panel);
    connect(m_autoApplyCheck, &QCheckBox::toggled, this, [](bool checked) {
        QSettings().setValue(QStringLiteral("autoApply"), checked);
    });
    layout->addWidget(m_autoApplyCheck);

    m_autostartCheck = new QCheckBox(QStringLiteral("Запускать при входе в Windows"), m_panel);
    connect(m_autostartCheck, &QCheckBox::toggled, this, [this](bool checked) { setAutostartEnabled(checked); });
    layout->addWidget(m_autostartCheck);

    auto *footer = new QHBoxLayout();
    footer->addStretch();
    auto *quitButton = new QPushButton(QStringLiteral("Выход"), m_panel);
    quitButton->setMinimumSize(90, 34);
    connect(quitButton, &QPushButton::clicked, qApp, &QCoreApplication::quit);
    footer->addWidget(quitButton);
    layout->addLayout(footer);

    m_panelVisibilityTimer = new QTimer(this);
    m_panelVisibilityTimer->setInterval(150);
    connect(m_panelVisibilityTimer, &QTimer::timeout, this, [this]() {
        if (!m_panel || !m_panel->isVisible())
            return;
        QWidget *activePopup = QApplication::activePopupWidget();
        if (activePopup && activePopup != m_panel)
            return; // открыт дочерний список (например, выбор монитора)
#ifdef Q_OS_WIN
        // Если фокус ушёл к другому окну (в том числе к меню «Пуск» или панели задач),
        // сразу скрываем панель: она не остаётся на заднем плане и не блокирует работу.
        const HWND panelHwnd = reinterpret_cast<HWND>(m_panel->winId());
        const HWND foreground = GetForegroundWindow();
        if (foreground && foreground != panelHwnd)
            hidePanel();
#endif
    });
}

void TrayController::buildTray()
{
    m_trayIcon = new QSystemTrayIcon(makeTrayIcon(), this);
    connect(m_trayIcon, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::Context)
            togglePanel();
    });
    m_trayIcon->show();
}

QWidget *TrayController::createSliderRow(Feature &feature)
{
    auto *row = new QWidget(m_panel);
    auto *layout = new QVBoxLayout(row);
    layout->setContentsMargins(0, 2, 0, 2);
    layout->setSpacing(4);

    auto *label = new QLabel(QStringLiteral("%1: —").arg(feature.title), row);
    QFont labelFont = label->font();
    labelFont.setPointSize(11);
    label->setFont(labelFont);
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

    return row;
}

void TrayController::readInitialState()
{
    QSettings settings;
    const bool autoApply = settings.value(QStringLiteral("autoApply"), true).toBool();
    {
        QSignalBlocker blocker(m_autoApplyCheck);
        m_autoApplyCheck->setChecked(autoApply);
    }
    loadAutostartSetting();
    loadMonitorState();
}

void TrayController::loadMonitorState()
{
    QSettings settings;
    const bool autoApply = settings.value(QStringLiteral("autoApply"), true).toBool();
    const QList<Feature *> features = {&m_brightness, &m_contrast, &m_redGain, &m_greenGain, &m_blueGain};

    for (Feature *feature : features) {
        feature->available = false;
        feature->slider->setEnabled(false);
        feature->resetButton->setEnabled(false);
        feature->label->setText(QStringLiteral("%1: —").arg(feature->title));
    }
    m_statusLabel->setVisible(false);
    m_statusLabel->clear();

    QVector<DdcMonitor::MonitorInfo> monitors;
    QString error;
    const bool hasMonitors = DdcMonitor::listMonitors(&monitors, &error);
    {
        QSignalBlocker blocker(m_monitorCombo);
        m_monitorCombo->clear();
        m_monitorKeys.clear();
        for (const DdcMonitor::MonitorInfo &monitor : monitors) {
            QString display = monitor.description;
            if (display.isEmpty())
                display = monitor.deviceName;
            else if (!monitor.deviceName.isEmpty())
                display += QStringLiteral(" (%1)").arg(monitor.deviceName);
            if (display.isEmpty())
                display = QStringLiteral("Монитор %1").arg(m_monitorKeys.size() + 1);
            m_monitorCombo->addItem(display);
            m_monitorKeys.append(monitor.key);
        }
    }
    m_monitorRow->setVisible(monitors.size() > 1);

    const QString preferredKey = settings.value(QStringLiteral("monitor/key")).toString();
    if (hasMonitors && !m_monitor.open(preferredKey, &error)) {
        // open() уже заполнил error; на случай неожиданного сбоя.
        if (error.isEmpty())
            error = QStringLiteral("не удалось открыть монитор");
    }

    if (!hasMonitors || !m_monitor.isOpen()) {
        m_statusLabel->setText(QStringLiteral("DDC/CI недоступен: %1").arg(error));
        m_statusLabel->setVisible(true);
        m_trayIcon->setToolTip(kProgramName + QStringLiteral(" — монитор не найден"));
        updateRgbPresetIndicators();
        return;
    }

    const int currentIndex = m_monitorKeys.indexOf(m_monitor.key());
    if (currentIndex >= 0) {
        QSignalBlocker blocker(m_monitorCombo);
        m_monitorCombo->setCurrentIndex(currentIndex);
    }
    if (!preferredKey.isEmpty() && preferredKey != m_monitor.key())
        settings.setValue(QStringLiteral("monitor/key"), m_monitor.key());

    for (Feature *feature : features) {
        quint32 current = 0;
        quint32 maximum = 0;
        if (!m_monitor.getVcp(feature->code, &current, &maximum) || maximum == 0) {
            feature->available = false;
            continue;
        }

        // Автоприменение при старте/смене монитора: сохранённое целевое значение
        // (в процентах от максимума) пересчитывается под максимум текущего монитора
        // и записывается, если отличается от текущего. При выключенной опции
        // показываем текущее состояние.
        if (autoApply) {
            double percent = 0.0;
            bool hasTarget = false;
            if (settings.contains(feature->percentKey)) {
                percent = settings.value(feature->percentKey).toDouble();
                hasTarget = true;
            } else if (settings.contains(feature->settingsKey)) {
                // Миграция старых абсолютных значений: для максимума 100 они
                // совпадают с процентами, значения больше 100 пересчитываются
                // относительно текущего максимума монитора.
                const double legacy = settings.value(feature->settingsKey).toDouble();
                percent = legacy <= 100.0 ? legacy : legacy * 100.0 / static_cast<double>(maximum);
                percent = qBound(0.0, percent, 100.0);
                settings.setValue(feature->percentKey, percent);
                hasTarget = true;
            }

            if (hasTarget) {
                const quint32 target = static_cast<quint32>(valueFromPercent(qBound(0.0, percent, 100.0), maximum));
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
        }

        feature->available = true;
        feature->maximum = maximum;
        feature->slider->setEnabled(true);
        feature->resetButton->setEnabled(true);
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

int TrayController::defaultFor(const Feature &feature) const
{
    return percentOfMax(feature.defaultPercent, feature.maximum);
}

void TrayController::resetFeature(Feature &feature)
{
    if (!feature.available || !feature.slider)
        return;
    const int target = defaultFor(feature);
    {
        QSignalBlocker blocker(feature.slider);
        feature.slider->setValue(target);
    }
    feature.label->setText(QStringLiteral("%1: %2").arg(feature.title).arg(target));
    feature.timer->start();
    updateRgbPresetIndicators();
}

void TrayController::resetAllFeatures()
{
    for (Feature *feature : {&m_brightness, &m_contrast, &m_redGain, &m_greenGain, &m_blueGain})
        resetFeature(*feature);
}

void TrayController::applyRgbPreset(const RgbPreset &preset)
{
    const struct
    {
        Feature *feature;
        int percent;
    } targets[] = {{&m_redGain, preset.redPercent},
                   {&m_greenGain, preset.greenPercent},
                   {&m_blueGain, preset.bluePercent}};
    for (const auto &target : targets) {
        Feature &feature = *target.feature;
        if (!feature.available || !feature.slider)
            continue;
        const int value = percentOfMax(target.percent, feature.maximum);
        {
            QSignalBlocker blocker(feature.slider);
            feature.slider->setValue(value);
        }
        feature.label->setText(QStringLiteral("%1: %2").arg(feature.title).arg(value));
        feature.timer->start();
    }
    updateRgbPresetIndicators();
}

void TrayController::setPresetControlsEnabled(bool enabled)
{
    if (m_customPresetButton)
        m_customPresetButton->setEnabled(enabled);
    for (const RgbPreset &preset : m_rgbPresets) {
        if (preset.button)
            preset.button->setEnabled(enabled);
    }
}

void TrayController::updateRgbPresetIndicators()
{
    if (!m_customPresetButton || !m_presetGroup)
        return;

    const bool rgbAvailable = m_redGain.available && m_greenGain.available && m_blueGain.available
                              && m_redGain.slider && m_greenGain.slider && m_blueGain.slider;
    setPresetControlsEnabled(rgbAvailable);
    if (!rgbAvailable) {
        m_presetGroup->setExclusive(false);
        m_customPresetButton->setChecked(false);
        for (const RgbPreset &preset : m_rgbPresets) {
            if (preset.button)
                preset.button->setChecked(false);
        }
        m_presetGroup->setExclusive(true);
        return;
    }

    const int r = m_redGain.slider->value();
    const int g = m_greenGain.slider->value();
    const int b = m_blueGain.slider->value();
    int activeIndex = -1;
    for (int i = 0; i < m_rgbPresets.size(); ++i) {
        const RgbPreset &preset = m_rgbPresets.at(i);
        if (r == percentOfMax(preset.redPercent, m_redGain.maximum)
            && g == percentOfMax(preset.greenPercent, m_greenGain.maximum)
            && b == percentOfMax(preset.bluePercent, m_blueGain.maximum)) {
            activeIndex = i;
            break;
        }
    }

    m_presetGroup->setExclusive(false);
    m_customPresetButton->setChecked(activeIndex < 0);
    for (int i = 0; i < m_rgbPresets.size(); ++i) {
        const RgbPreset &preset = m_rgbPresets.at(i);
        if (preset.button)
            preset.button->setChecked(i == activeIndex);
    }
    m_presetGroup->setExclusive(true);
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
    if (m_monitor.getVcp(feature.code, &current, &maximum) && maximum > 0) {
        actual = static_cast<int>(current);
        feature.maximum = maximum;
    }

    {
        QSignalBlocker blocker(feature.slider);
        feature.slider->setValue(actual);
    }
    feature.label->setText(QStringLiteral("%1: %2").arg(feature.title).arg(actual));
    // Целевое значение храним в процентах от максимума, чтобы настройки
    // корректно переносились между мониторами с разной шкалой VCP.
    QSettings().setValue(feature.percentKey, percentFromValue(actual, feature.maximum));
    updateRgbPresetIndicators();
    refreshTooltip();
}

void TrayController::showPanel()
{
    if (!m_panel)
        return;
    m_panel->ensurePolished();
    const QPoint cursorPos = QCursor::pos();
    QScreen *screen = QGuiApplication::screenAt(cursorPos);
    if (!screen)
        screen = QGuiApplication::primaryScreen();

    const int maxHeight = screen ? screen->availableGeometry().height() : 10000;
    m_panel->setMaximumHeight(maxHeight);
    const int contentHeight = m_panelContent ? m_panelContent->sizeHint().height() : m_panel->sizeHint().height();
    const QSize size(430, qMin(contentHeight + 2, maxHeight));
    if (screen) {
        // Позиционируем панель в пределах рабочей области экрана (без панели задач).
        const QRect available = screen->availableGeometry();
        int x = cursorPos.x();
        int y = cursorPos.y();
        if (x + size.width() > available.right() + 1)
            x = available.right() - size.width() + 1;
        if (x < available.left())
            x = available.left();
        if (y + size.height() > available.bottom() + 1)
            y = cursorPos.y() - size.height() - 8;
        if (y < available.top())
            y = available.top();
        m_panel->resize(size);
        m_panel->move(x, y);
    } else {
        m_panel->resize(size);
        m_panel->move(cursorPos);
    }
    m_panel->show();
    activatePanelWindow(m_panel);
    if (m_panelVisibilityTimer)
        m_panelVisibilityTimer->start();
}

void TrayController::hidePanel()
{
    if (m_panel && m_panel->isVisible())
        m_panel->hide();
    m_lastPanelHide.restart();
    if (m_panelVisibilityTimer)
        m_panelVisibilityTimer->stop();
}

void TrayController::togglePanel()
{
    if (!m_panel)
        return;
    if (m_panel->isVisible()) {
        hidePanel();
        return;
    }
    // Клик по иконке трея, который только что скрыл панель через потерю фокуса,
    // не должен сразу открывать её заново.
    if (m_lastPanelHide.isValid() && m_lastPanelHide.elapsed() < 250)
        return;
    showPanel();
}

bool TrayController::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_panel) {
        if (event->type() == QEvent::WindowDeactivate) {
            // Не скрываем панель, если открыт её дочерний popup (например, список мониторов).
            QWidget *activePopup = QApplication::activePopupWidget();
            if (!activePopup || activePopup == m_panel)
                hidePanel();
        } else if (event->type() == QEvent::Hide) {
            m_lastPanelHide.restart();
        }
    }
    return QObject::eventFilter(watched, event);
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
    if (!m_autostartCheck)
        return;
    QSettings run(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"),
                  QSettings::NativeFormat);
    const bool enabled = run.contains(kProgramName);
    {
        QSignalBlocker blocker(m_autostartCheck);
        m_autostartCheck->setChecked(enabled);
    }
    // Если автозапуск включён, обновляем путь на текущее расположение exe
    // (полезно, если папку с программой перенесли).
    if (enabled) {
        const QString expected = QLatin1Char('"') + QDir::toNativeSeparators(QCoreApplication::applicationFilePath())
                                 + QLatin1Char('"') + QStringLiteral(" --autostart");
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
                             + QLatin1Char('"') + QStringLiteral(" --autostart");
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
