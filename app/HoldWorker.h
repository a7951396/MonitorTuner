#pragma once

#include <QThread>

#include <atomic>

// Поток периодической перезаписи целевой яркости (0x10).
// Нужен для пресетов, где прошивка монитора возвращает картинку к пресетной,
// при этом DDC/CI-чтение продолжает отдавать записанное значение.
// Контраст не удерживается: он сохраняется без перезаписи.
// Работает с собственным хэндлом DdcMonitor, открытым внутри потока.
class HoldWorker : public QThread
{
    Q_OBJECT
public:
    explicit HoldWorker(QObject *parent = nullptr);
    ~HoldWorker() override;

    // Запуск цикла перезаписи (если ещё не запущен) и установка целевой яркости.
    // Отрицательное значение — не удерживать.
    void startHold(int brightness);
    // Обновление целевой яркости на лету.
    void updateTarget(int brightness);
    // Период между записями яркости, мс.
    void setIntervalMs(int intervalMs);
    // Остановка цикла и ожидание завершения потока.
    void stopHold();
    bool isHolding() const { return m_running.load(); }

protected:
    void run() override;

private:
    std::atomic<bool> m_running{false};
    std::atomic<int> m_brightness{-1};
    std::atomic<int> m_intervalMs{500};
};
