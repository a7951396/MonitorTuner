#include "HoldWorker.h"

#include "ddc/DdcMonitor.h"

namespace {

constexpr quint8 kVcpBrightness = 0x10;
constexpr quint8 kVcpContrast = 0x12;
// Пауза между циклами записи. Одна DDC/CI-команда синхронная и занимает
// десятки миллисекунд, поэтому реальный период цикла — время записи + 5 мс.
constexpr unsigned long kIdleGapMs = 5;

} // namespace

HoldWorker::HoldWorker(QObject *parent)
    : QThread(parent)
{
}

HoldWorker::~HoldWorker()
{
    stopHold();
}

void HoldWorker::startHold(int brightness, int contrast)
{
    m_brightness.store(brightness);
    m_contrast.store(contrast);
    m_running.store(true);
    if (!isRunning())
        start();
}

void HoldWorker::updateTargets(int brightness, int contrast)
{
    m_brightness.store(brightness);
    m_contrast.store(contrast);
}

void HoldWorker::stopHold()
{
    m_running.store(false);
    if (isRunning())
        wait();
}

void HoldWorker::run()
{
    DdcMonitor monitor;
    QString error;
    if (!monitor.open(&error)) {
        m_running.store(false);
        return;
    }

    while (m_running.load()) {
        // Отрицательное значение — код недоступен, пропускаем.
        const int brightness = m_brightness.load();
        if (brightness >= 0)
            monitor.setVcp(kVcpBrightness, static_cast<quint32>(brightness));
        const int contrast = m_contrast.load();
        if (contrast >= 0)
            monitor.setVcp(kVcpContrast, static_cast<quint32>(contrast));
        msleep(kIdleGapMs);
    }
}
