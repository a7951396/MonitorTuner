#pragma once

#include <QString>

// Единая точка смены имени программы (exe, QSettings, трей, автозапуск).
inline QString appName()
{
    return QStringLiteral("MonitorTuner");
}
