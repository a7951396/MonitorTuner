#include "HoldWorker.h"

#include "ddc/DdcMonitor.h"

namespace {

constexpr quint8 kVcpBrightness = 0x10;
// Сон разбит на мелкие шаги, чтобы stopHold() завершался быстро
// независимо от выбранного периода удержания.
constexpr unsigned long kSleepStepMs = 25;

} // namespace

HoldWorker::HoldWorker(QObject *parent)
    : QThread(parent)
{
}

HoldWorker::~HoldWorker()
{
    stopHold();
}

void HoldWorker::startHold(int brightness)
{
    m_brightness.store(brightness);
    m_running.store(true);
    if (!isRunning())
        start();
}

void HoldWorker::updateTarget(int brightness)
{
    m_brightness.store(brightness);
}

void HoldWorker::setIntervalMs(int intervalMs)
{
    m_intervalMs.store(intervalMs > 0 ? intervalMs : 500);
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

        const int intervalMs = m_intervalMs.load();
        for (int slept = 0; slept < intervalMs && m_running.load(); slept += static_cast<int>(kSleepStepMs))
            msleep(kSleepStepMs);
    }
}
