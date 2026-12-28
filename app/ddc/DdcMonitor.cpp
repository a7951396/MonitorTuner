#include "DdcMonitor.h"

#include <QVector>

#include <vector>

#include <windows.h>
#include <lowlevelmonitorconfigurationapi.h>
#include <physicalmonitorenumerationapi.h>

namespace {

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
    m_description.clear();
}

bool DdcMonitor::open(QString *errorMessage)
{
    close();

    QVector<HMONITOR> monitors;
    EnumDisplayMonitors(nullptr, nullptr, collectMonitorProc, reinterpret_cast<LPARAM>(&monitors));
    if (monitors.isEmpty()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("мониторы не найдены");
        return false;
    }

    QString lastError;
    for (HMONITOR hMonitor : monitors) {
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

        bool selected = false;
        for (DWORD i = 0; i < count; ++i) {
            HANDLE handle = physical[i].hPhysicalMonitor;
            DWORD current = 0;
            DWORD maximum = 0;
            const bool responds = GetVCPFeatureAndVCPFeatureReply(handle, 0x10, nullptr, &current, &maximum)
                                  && maximum > 0;
            if (responds && !selected) {
                // Оставляем хэндл первого ответившего монитора, остальные закрываем.
                // ВАЖНО: dxva2 может вернуть хэндл 0 (это валидный псевдо-хэндл первого
                // физического монитора), поэтому признак открытия — отдельный флаг m_open,
                // а не ненулевое значение m_handle.
                m_handle = handle;
                m_open = true;
                selected = true;
                m_description = QString::fromWCharArray(physical[i].szPhysicalMonitorDescription);
                continue;
            }
            DestroyPhysicalMonitor(handle);
        }
        if (selected)
            return true;
    }

    if (errorMessage) {
        *errorMessage = lastError.isEmpty()
                            ? QStringLiteral("ни один монитор не ответил на VCP 0x10 (DDC/CI)")
                            : lastError;
    }
    return false;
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
