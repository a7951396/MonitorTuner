r"""Проверка записи стандартных кодов, не заявленных в capabilities BenQ.

Кандидаты (MCCS, в capabilities GW2255 отсутствуют):
    0x0C — Color temperature request (в пресетах 4/5/8/11: 40/70/126/0)
    0x6C / 0x6E / 0x70 — Video black level Red/Green/Blue (50/100)

Результат проверки 2026-12-28:
    - 0x0C записываем, но запись 40 переключает picture mode (0x14) на 4;
      восстановление — только через запись исходного пресета 0x14;
    - 0x6C / 0x6E / 0x70 записываемы, readback совпадает, baseline 50.

Скрипт запоминает исходный пресет 0x14 и восстанавливает его в finally.

Запуск:
    $env:UV_CACHE_DIR='D:\DevCache\uv'
    uv run python diagnostics/probe_extra_controls.py
"""

from __future__ import annotations

import json
import sys
import time
from datetime import datetime
from pathlib import Path

from monitorcontrol.vcp import VCPError, get_vcps

REPORTS_DIR = Path(__file__).resolve().parent / "reports"
SETTLE_SECONDS = 0.5
PRESET_CODE = 0x14

# code -> (name, test value); для 0x0C baseline не восстанавливается напрямую
CANDIDATES = {
    0x0C: ("Color temperature request", 40),
    0x6C: ("Video black level Red", 60),
    0x6E: ("Video black level Green", 60),
    0x70: ("Video black level Blue", 60),
}


def main() -> int:
    vcps = get_vcps()
    if not vcps:
        print("Физические VCP не найдены.", file=sys.stderr)
        return 1
    vcp = vcps[0]

    original_preset, _ = vcp.get_vcp_feature(PRESET_CODE)

    results = []
    try:
        for code, (name, test_value) in CANDIDATES.items():
            try:
                base, maximum = vcp.get_vcp_feature(code)
            except VCPError as exc:
                print(f"0x{code:02X} {name}: чтение не удалось: {exc}")
                results.append({"code": f"0x{code:02X}", "name": name, "error": str(exc)})
                continue

            value = min(test_value, maximum) if maximum > 0 else test_value
            if value == base:
                value = max(0, min(maximum, base + 10)) if base + 10 != base else base
            entry = {
                "code": f"0x{code:02X}",
                "name": name,
                "baseline": base,
                "max": maximum,
                "written": value,
                "write_ok": False,
                "readback": None,
                "applied": False,
                "restored": False,
            }
            try:
                vcp.set_vcp_feature(code, value)
                entry["write_ok"] = True
                time.sleep(SETTLE_SECONDS)
                back, _ = vcp.get_vcp_feature(code)
                preset, _ = vcp.get_vcp_feature(PRESET_CODE)
                entry["readback"] = back
                entry["preset_after"] = preset
                entry["applied"] = back == value
                print(f"0x{code:02X} {name}: {base}/{maximum} -> запись {value} -> readback {back}, "
                      f"preset={preset} ({'принято' if entry['applied'] else 'не изменилось / отклонено'})",
                      flush=True)
            except VCPError as exc:
                entry["error"] = str(exc)
                print(f"0x{code:02X} {name}: ошибка записи: {exc}", flush=True)
            finally:
                if code == 0x0C:
                    # Запись 0x0C меняет picture mode — восстанавливаем пресет.
                    try:
                        vcp.set_vcp_feature(PRESET_CODE, original_preset)
                        time.sleep(SETTLE_SECONDS)
                        back, _ = vcp.get_vcp_feature(code)
                        preset, _ = vcp.get_vcp_feature(PRESET_CODE)
                        entry["restore_readback"] = back
                        entry["restored"] = (preset == original_preset and back == base)
                    except VCPError as exc:
                        entry["restore_error"] = str(exc)
                else:
                    try:
                        vcp.set_vcp_feature(code, base)
                        time.sleep(SETTLE_SECONDS)
                        back, _ = vcp.get_vcp_feature(code)
                        entry["restore_readback"] = back
                        entry["restored"] = back == base
                    except VCPError as exc:
                        entry["restore_error"] = str(exc)
                print(f"  restore -> {entry.get('restore_readback', entry.get('restore_error'))}", flush=True)
            results.append(entry)
    finally:
        try:
            vcp.set_vcp_feature(PRESET_CODE, original_preset)
            time.sleep(SETTLE_SECONDS)
        except VCPError as exc:
            print(f"ОШИБКА восстановления пресета {original_preset}: {exc}", file=sys.stderr)

    report = {
        "script": Path(__file__).name,
        "generated_at": datetime.now().isoformat(timespec="seconds"),
        "monitor": getattr(vcp, "description", None) or "unknown",
        "original_preset": original_preset,
        "results": results,
    }
    REPORTS_DIR.mkdir(parents=True, exist_ok=True)
    stamp = datetime.now().strftime("%Y%m%d-%H%M%S")
    path = REPORTS_DIR / f"probe_extra_controls_{stamp}.json"
    path.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    print(f"Отчёт сохранён: {path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
