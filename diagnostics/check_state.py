r"""Сверка текущего состояния монитора с базовой линией.

READ-ONLY: скрипт только читает VCP-коды, ничего не записывает.

Проверяемые коды (те же, что в test_write_support.py):
    0x10 Luminance (яркость)
    0x12 Contrast (контраст)
    0x14 Picture Mode (пресет)
    0x16 / 0x18 / 0x1A RGB-gain

Базовая линия зафиксирована в diagnostics/reports/
write_support_20261227-163545.json после восстановления:
    яркость=55, контраст=50, пресет=11, R=100, G=100, B=92.

Назначение: понять, дрейфовало ли состояние монитора после завершения
диагностики (например, из-за сна/пробуждения, смены входа или внешнего
ПО), до обсуждения поведения сброса с пользователем.

Запуск:
    $env:UV_CACHE_DIR='D:\DevCache\uv'
    uv run python diagnostics/check_state.py
"""

import json
import sys
from datetime import datetime
from pathlib import Path

from monitorcontrol.vcp import get_vcps, VCPError

REPORTS_DIR = Path(__file__).resolve().parent / "reports"

# Коды и человеческие имена.
TARGET_CODES = {
    0x10: "Luminance (яркость)",
    0x12: "Contrast (контраст)",
    0x14: "Picture Mode (пресет)",
    0x16: "Red gain",
    0x18: "Green gain",
    0x1A: "Blue gain",
}

# Базовая линия после восстановления в write-тесте (отчёт
# write_support_20261227-163545.json).
BASELINE = {
    0x10: 55,
    0x12: 50,
    0x14: 11,
    0x16: 100,
    0x18: 100,
    0x1A: 92,
}


def read_feature(vcp, code):
    """Чтение (current, max); при ошибке — (None, текст ошибки)."""
    try:
        return vcp.get_vcp_feature(code)
    except VCPError as e:
        return None, str(e)


def main() -> int:
    vcp_list = get_vcps()
    if not vcp_list:
        print("DDC/CI мониторы не найдены", file=sys.stderr)
        return 1
    vcp = vcp_list[0]

    current = {}
    errors = {}
    maxima = {}

    for code, name in TARGET_CODES.items():
        value, info = read_feature(vcp, code)
        if value is None:
            errors[hex(code)] = info
            continue
        current[hex(code)] = value
        maxima[hex(code)] = info

    # Сравнение с базовой линией.
    drift = {
        hex(code): {"current": current.get(hex(code)), "baseline": BASELINE[code]}
        for code in TARGET_CODES
        if current.get(hex(code)) != BASELINE[code]
    }

    print(f"Монитор: {vcp.description}")
    for code, name in TARGET_CODES.items():
        cur = current.get(hex(code))
        if cur is None:
            print(f"  {hex(code)} {name}: ошибка чтения — {errors.get(hex(code))}")
        else:
            mark = "ОК" if cur == BASELINE[code] else f"ДРЕЙФ (база={BASELINE[code]})"
            print(f"  {hex(code)} {name}: {cur}  {mark}")

    report = {
        "script": Path(__file__).name,
        "generated_at": datetime.now().isoformat(timespec="seconds"),
        "monitor": vcp.description,
        "read_only": True,
        "baseline": {hex(k): v for k, v in BASELINE.items()},
        "current": current,
        "maxima": maxima,
        "read_errors": errors,
        "drift": drift,
        "drift_detected": bool(drift),
    }

    REPORTS_DIR.mkdir(parents=True, exist_ok=True)
    stamp = datetime.now().strftime("%Y%m%d-%H%M%S")
    path = REPORTS_DIR / f"check_state_{stamp}.json"
    path.write_text(json.dumps(report, ensure_ascii=False, indent=2),
                    encoding="utf-8")
    print(f"Отчёт: {path}")
    print(f"Дрейф относительно базовой линии: {'обнаружен' if drift else 'нет'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
