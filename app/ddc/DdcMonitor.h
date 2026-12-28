#pragma once

#include <QString>

// Обёртка над Win32 dxva2 API для доступа к VCP-функциям монитора по DDC/CI.
// Повторяет цепочку вызовов monitorcontrol/vcp/vcp_windows.py.
class DdcMonitor
{
public:
    DdcMonitor() = default;
    ~DdcMonitor();

    DdcMonitor(const DdcMonitor &) = delete;
    DdcMonitor &operator=(const DdcMonitor &) = delete;

    // Перечисляет физические мониторы и открывает первый, ответивший на VCP 0x10 (яркость).
    bool open(QString *errorMessage = nullptr);
    void close();
    bool isOpen() const { return m_open; }

    // Название физического монитора (из PHYSICAL_MONITOR), например "Generic PnP Monitor".
    QString description() const { return m_description; }

    // Чтение VCP: текущее и максимальное значение. false при ошибке.
    bool getVcp(quint8 code, quint32 *current, quint32 *maximum) const;
    // Запись VCP. false при ошибке.
    bool setVcp(quint8 code, quint32 value) const;

private:
    void *m_handle = nullptr;
    bool m_open = false;
    QString m_description;
};
