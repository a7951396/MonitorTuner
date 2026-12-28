#include "DdcMonitor.h"

#include <QVector>

#include <vector>

#include <windows.h>
#include <lowlevelmonitorconfigurationapi.h>
#include <physicalmonitorenumerationapi.h>

namespace {

struct PhysicalEntry
{
    HANDLE handle = nullptr;
    QString key;
    QString description;
    QString deviceName;
    bool responds = false;
};

BOOL CALLBACK collectMonitorProc(HMONITOR hMonitor, HDC, LPRECT, LPARAM lParam)
{
    auto *monitors = reinterpret_cast<QVector<HMONITOR> *>(lParam);
    monitors->append(hMonitor);
    return TRUE;
}

QString lastErrorText(const QString &what)
{
    return QStringLiteral("%1 (код ошибки %2)").arg(what).arg(GetLastError());
}

bool collectPhysicalMonitors(QVector<PhysicalEntry> *entries, QString *errorMessage)
{
    QVector<HMONITOR> monitors;
    EnumDisplayMonitors(nullptr, nullptr, collectMonitorProc, reinterpret_cast<LPARAM>(&monitors));
    if (monitors.isEmpty()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("мониторы не найдены");
        return false;
    }

    QString lastError;
    for (HMONITOR hMonitor : monitors) {
        QString deviceName;
        MONITORINFOEXW monitorInfo = {};
        monitorInfo.cbSize = sizeof(monitorInfo);
        if (GetMonitorInfoW(hMonitor, &monitorInfo))
            deviceName = QString::fromWCharArray(monitorInfo.szDevice);

        DWORD count = 0;
        if (!GetNumberOfPhysicalMonitorsFromHMONITOR(hMonitor, &count)) {
            lastError = lastErrorText(QStringLiteral("GetNumberOfPhysicalMonitorsFromHMONITOR"));
            continue;
        }
        if (count == 0)
            continue;

        std::vector<PHYSICAL_MONITOR> physical(count);
        if (!GetPhysicalMonitorsFromHMONITOR(hMonitor, count, physical.data())) {
            lastError = lastErrorText(QStringLiteral("GetPhysicalMonitorsFromHMONITOR"));
            continue;
        }

        for (DWORD i = 0; i < count; ++i) {
            PhysicalEntry entry;
            entry.handle = physical[i].hPhysicalMonitor;
            entry.description = QString::fromWCharArray(physical[i].szPhysicalMonitorDescription);
            entry.deviceName = deviceName;
            entry.key = deviceName + QLatin1Char('|') + QString::number(i) + QLatin1Char('|') + entry.description;
            entries->append(entry);
        }
    }

    if (entries->isEmpty()) {
        if (errorMessage) {
            *errorMessage = lastError.isEmpty()
                                ? QStringLiteral("физические мониторы не найдены")
                                : lastError;
        }
        return false;
    }
    return true;
}

void destroyEntries(const QVector<PhysicalEntry> &entries)
{
    for (const PhysicalEntry &entry : entries)
        DestroyPhysicalMonitor(entry.handle);
}

bool probeBrightness(HANDLE handle)
{
    DWORD current = 0;
    DWORD maximum = 0;
    return GetVCPFeatureAndVCPFeatureReply(handle, 0x10, nullptr, &current, &maximum) && maximum > 0;
}

} // namespace

DdcMonitor::~DdcMonitor()
{
    close();
}

void DdcMonitor::close()
{
    if (m_open) {
        DestroyPhysicalMonitor(static_cast<HANDLE>(m_handle));
        m_handle = nullptr;
        m_open = false;
    }
    m_key.clear();
    m_description.clear();
}

bool DdcMonitor::listMonitors(QVector<MonitorInfo> *monitors, QString *errorMessage)
{
    if (!monitors)
        return false;
    monitors->clear();

    QVector<PhysicalEntry> entries;
    if (!collectPhysicalMonitors(&entries, errorMessage))
        return false;

    for (PhysicalEntry &entry : entries) {
        entry.responds = probeBrightness(entry.handle);
        if (entry.responds)
            monitors->append(MonitorInfo{entry.key, entry.description, entry.deviceName});
    }
    destroyEntries(entries);

    if (monitors->isEmpty()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("ни один монитор не ответил на VCP 0x10 (DDC/CI)");
        }
        return false;
    }
    return true;
}

bool DdcMonitor::open(const QString &preferredKey, QString *errorMessage)
{
    close();

    QVector<PhysicalEntry> entries;
    if (!collectPhysicalMonitors(&entries, errorMessage)) {
        destroyEntries(entries);
        return false;
    }

    for (PhysicalEntry &entry : entries)
        entry.responds = probeBrightness(entry.handle);

    int selected = -1;
    if (!preferredKey.isEmpty()) {
        for (int i = 0; i < entries.size(); ++i) {
            if (entries.at(i).responds && entries.at(i).key == preferredKey) {
                selected = i;
                break;
            }
        }
    }
    if (selected < 0) {
        for (int i = 0; i < entries.size(); ++i) {
            if (entries.at(i).responds) {
                selected = i;
                break;
            }
        }
    }

    if (selected < 0) {
        destroyEntries(entries);
        if (errorMessage) {
            *errorMessage = QStringLiteral("ни один монитор не ответил на VCP 0x10 (DDC/CI)");
        }
        return false;
    }

    PhysicalEntry &chosen = entries[selected];
    // ВАЖНО: dxva2 может вернуть хэндл 0 (это валидный псевдо-хэндл первого
    // физического монитора), поэтому признак открытия — отдельный флаг m_open,
    // а не ненулевое значение m_handle.
    m_handle = chosen.handle;
    m_open = true;
    m_key = chosen.key;
    m_description = chosen.description;

    for (int i = 0; i < entries.size(); ++i) {
        if (i != selected)
            DestroyPhysicalMonitor(entries.at(i).handle);
    }
    return true;
}

bool DdcMonitor::getVcp(quint8 code, quint32 *current, quint32 *maximum) const
{
    if (!m_open)
        return false;
    DWORD currentValue = 0;
    DWORD maxValue = 0;
    if (!GetVCPFeatureAndVCPFeatureReply(static_cast<HANDLE>(m_handle),
                                         static_cast<BYTE>(code),
                                         nullptr,
                                         &currentValue,
                                         &maxValue)) {
        return false;
    }
    if (current)
        *current = currentValue;
    if (maximum)
        *maximum = maxValue;
    return true;
}

bool DdcMonitor::setVcp(quint8 code, quint32 value) const
{
    if (!m_open)
        return false;
    return SetVCPFeature(static_cast<HANDLE>(m_handle), static_cast<BYTE>(code), value) != FALSE;
}
