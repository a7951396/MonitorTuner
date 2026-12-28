#pragma once

#include <QString>
#include <QVector>

// Обёртка над Win32 dxva2 API для доступа к VCP-функциям монитора по DDC/CI.
// Повторяет цепочку вызовов monitorcontrol/vcp/vcp_windows.py.
class DdcMonitor
{
public:
    struct MonitorInfo
    {
        QString key;         // стабильный ключ для QSettings (устройство + индекс + описание)
        QString description; // описание физического монитора
        QString deviceName;  // например \\.\DISPLAY1
    };

    DdcMonitor() = default;
    ~DdcMonitor();

    DdcMonitor(const DdcMonitor &) = delete;
    DdcMonitor &operator=(const DdcMonitor &) = delete;

    // Перечисляет физические мониторы, отвечающие на VCP 0x10 (яркость).
    static bool listMonitors(QVector<MonitorInfo> *monitors, QString *errorMessage = nullptr);

    // Открывает монитор с указанным ключом; если ключ пуст или не найден —
    // первый монитор, ответивший на VCP 0x10 (яркость).
    bool open(const QString &preferredKey = QString(), QString *errorMessage = nullptr);
    void close();
    bool isOpen() const { return m_open; }

    // Название и ключ открытого физического монитора.
    QString description() const { return m_description; }
    QString key() const { return m_key; }

    // Чтение VCP: текущее и максимальное значение. false при ошибке.
    bool getVcp(quint8 code, quint32 *current, quint32 *maximum) const;
    // Запись VCP. false при ошибке.
    bool setVcp(quint8 code, quint32 value) const;

private:
    void *m_handle = nullptr;
    bool m_open = false;
    QString m_key;
    QString m_description;
};
