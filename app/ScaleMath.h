#pragma once

#include <QtGlobal>

// Пересчёт значений VCP между процентами и абсолютной шкалой монитора.
// Вынесено отдельно, чтобы логику можно было покрыть тестами без DDC/CI.
namespace ScaleMath {

inline int valueFromPercent(double percent, quint32 maximum)
{
    if (maximum == 0)
        return 0;
    const double clamped = qBound(0.0, percent, 100.0);
    return qBound(0, qRound(clamped * static_cast<double>(maximum) / 100.0), static_cast<int>(maximum));
}

inline double percentFromValue(int value, quint32 maximum)
{
    if (maximum == 0)
        return 0.0;
    const double clamped = qBound(0.0, static_cast<double>(value), static_cast<double>(maximum));
    return clamped * 100.0 / static_cast<double>(maximum);
}

// Старые версии хранили абсолютные значения. На мониторе с максимумом 100
// они совпадают с процентами; для значений больше 100 пересчитываем от
// текущего максимума.
inline double legacyAbsoluteToPercent(double legacyValue, quint32 maximum)
{
    if (legacyValue <= 100.0)
        return qBound(0.0, legacyValue, 100.0);
    if (maximum == 0)
        return 0.0;
    return qBound(0.0, legacyValue * 100.0 / static_cast<double>(maximum), 100.0);
}

} // namespace ScaleMath
