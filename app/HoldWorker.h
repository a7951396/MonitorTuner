#pragma once

#include <QThread>

#include <atomic>

// Поток постоянной перезаписи целевых значений яркости (0x10) и контраста (0x12).
// Нужен для пресетов, где прошивка монитора возвращает картинку к пресетной,
// при этом DDC/CI-чтение продолжает отдавать записанное значение.
// Работает с собственным хэндлом DdcMonitor, открытым внутри потока.
class HoldWorker : public QThread
{
    Q_OBJECT
public:
    explicit HoldWorker(QObject *parent = nullptr);
    ~HoldWorker() override;

    // Запуск цикла перезаписи (если ещё не запущен) и установка целевых значений.
    // Отрицательное значение — код не удерживать.
    void startHold(int brightness, int contrast);
    // Обновление целевых значений на лету.
    void updateTargets(int brightness, int contrast);
    // Остановка цикла и ожидание завершения потока.
    void stopHold();
    bool isHolding() const { return m_running.load(); }

protected:
    void run() override;

private:
    std::atomic<bool> m_running{false};
    std::atomic<int> m_brightness{0};
    std::atomic<int> m_contrast{0};
};
