r"""Только-чтение зондирование VCP (MCCS) интерфейса монитора.

Выполняет:
1. Перечисление физических мониторов с поддержкой DDC/CI (get_vcps).
2. Чтение строки capabilities (VCP 3.0+).
3. Зондирование кодов 0x00–0xFF: get_vcp_feature для каждого кода.
   Ничего не записывает в монитор; каждая ошибка логируется отдельно.

Отчёт сохраняется в diagnostics/reports/ (не попадает в git).

Запуск:
    $env:UV_CACHE_DIR='D:\DevCache\uv'
    uv run python diagnostics/probe_vcp.py
"""

import json
import platform
import sys
import time
from datetime import datetime
from pathlib import Path

from monitorcontrol.vcp import get_vcps, VCPError

REPORTS_DIR = Path(__file__).resolve().parent / "reports"


def classify_error(exc: Exception) -> str:
    """Отображение исключения в категорию статуса.

    В monitorcontrol 4.2.0 на Windows ошибки VCP — обычные VCPError
    (VCPIOError/VCPPermissionError используются только на Linux).
    Текст 'failed to get VCP feature' означает, что код не поддержан
    или монитор не ответил на чтение.
    """
    msg = str(exc)
    if "failed to get VCP feature" in msg:
        return "no_response"  # вероятно, код не поддерживается
    return "error"


def main() -> int:
    ts = datetime.now().strftime("%Y%m%d-%H%M%S")
    out_path = REPORTS_DIR / f"probe_vcp_{ts}.json"
    REPORTS_DIR.mkdir(parents=True, exist_ok=True)

    vcp_list = get_vcps()
    print(f"Физических мониторов с DDC/CI: {len(vcp_list)}")
    if not vcp_list:
        print("Мониторы не найдены — прервано.", file=sys.stderr)
        return 1

    report = {
        "generated_at": datetime.now().isoformat(timespec="seconds"),
        "platform": platform.platform(),
        "python": platform.python_version(),
        "monitors": [],
    }

    for i, vcp in enumerate(vcp_list, start=1):
        entry = {
            "index": i,
            "description": vcp.description,
            "capabilities": None,
            "capabilities_error": None,
            "probes": [],
        }
        print(f"\n--- Монитор {i}: {vcp.description} ---")

        # Строка capabilities (VCP 3.0+)
        try:
            entry["capabilities"] = vcp.get_vcp_capabilities()
            print("Capabilities получена:")
            print(entry["capabilities"][:800])
        except VCPError as e:
            entry["capabilities_error"] = str(e)
            print(f"Capabilities недоступны: {e}")

        # Зондирование всех кодов 0x00–0xFF
        n_ok = 0
        slowest = (0.0, None)
        for code in range(0x100):
            t0 = time.perf_counter()
            try:
                current, max_val = vcp.get_vcp_feature(code)
                entry["probes"].append({
                    "code": code,
                    "code_hex": f"0x{code:02X}",
                    "status": "ok",
                    "current": current,
                    "max": max_val,
                })
                n_ok += 1
                print(f"0x{code:02X} OK  current={current} max={max_val}")
            except VCPError as e:
                entry["probes"].append({
                    "code": code,
                    "code_hex": f"0x{code:02X}",
                    "status": classify_error(e),
                    "error": str(e),
                })
            dt = time.perf_counter() - t0
            if dt > slowest[0]:
                slowest = (dt, code)
            if (code & 0x1F) == 0:  # индикатор прогресса каждые 32 кода
                print(f"  ...прогресс: 0x{code:02X}, найдено OK: {n_ok}")

        entry["summary"] = {
            "ok_count": n_ok,
            "slowest_seconds": round(slowest[0], 3),
            "slowest_code": f"0x{slowest[1]:02X}" if slowest[1] is not None else None,
            "ok_codes": [f"0x{p['code']:02X}" for p in entry["probes"] if p["status"] == "ok"],
        }
        print(f"\nИтог по монитору {i}: OK-кодов: {n_ok}, "
              f"самый медленный код: {entry['summary']['slowest_code']} "
              f"({entry['summary']['slowest_seconds']} с)")

        report["monitors"].append(entry)

    out_path.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    print(f"\nОтчёт сохранён: {out_path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
