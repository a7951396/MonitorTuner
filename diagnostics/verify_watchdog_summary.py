"""Офлайн-проверка исправленной сводки watchdog на готовом отчёте.

Пересчитывает summary из timeline отчёта по логике, идентичной
diagnostics/watchdog.py (исправленная), и печатает результат.
"""

import json
import re
import sys
from pathlib import Path

REPORT = Path(__file__).resolve().parent / "reports" / "watchdog_20261227-185249.json"


def compute_summary(report: dict, write_value: int) -> dict:
    timeline = report["timeline"]
    summary = {
        "brightness_reverted": None,
        "brightness_revert_delay_sec": None,
        "brightness_revert_target": None,
        "other_codes_changed": [],
    }
    write_t = None
    for ev in timeline:
        if ev["event"].startswith("WRITE 0x10"):
            write_t = ev["t_offset_sec"]
            break
    restore_t = None
    for ev in timeline:
        if ev["event"].startswith("RESTORE 0x10"):
            restore_t = ev["t_offset_sec"]
            break
    if write_t is not None and report["baseline"].get("0x10") is not None:
        observed = [
            ev for ev in timeline
            if ev["code"] == 0x10
            and ev["event"].startswith(("poll:", "verify:", "post-restore:"))
            and (restore_t is None or ev["t_offset_sec"] < restore_t)
        ]
        reverts = []
        for ev in observed:
            m = re.search(r"(\d+) -> (\d+)\s*$", ev["event"])
            if not m:
                continue
            prev, new = int(m.group(1)), int(m.group(2))
            if prev == write_value and new != write_value:
                reverts.append((ev["t_offset_sec"], new))
        if reverts:
            t_revert, target = reverts[0]
            summary["brightness_reverted"] = True
            summary["brightness_revert_delay_sec"] = round(t_revert - write_t, 3)
            summary["brightness_revert_target"] = target
        else:
            summary["brightness_reverted"] = False
        changed_codes = {
            ev["code"] for ev in timeline
            if ev["code"] not in (None, 0x10)
            and ev["t_offset_sec"] > write_t
            and ev["event"].startswith(("poll:", "verify:", "post-restore:"))
        }
        summary["other_codes_changed"] = [f"0x{c:02X}" for c in sorted(changed_codes)]
    return summary


def main() -> int:
    report = json.loads(REPORT.read_text(encoding="utf-8"))
    write_value = report["params"]["write_value"]
    new_summary = compute_summary(report, write_value)
    print(f"Отчёт: {REPORT.name}, write_value={write_value}")
    print(f"Старая сводка: {json.dumps(report['summary'], ensure_ascii=False)}")
    print(f"Новая сводка : {json.dumps(new_summary, ensure_ascii=False)}")
    if new_summary["brightness_reverted"] is False and not new_summary["other_codes_changed"]:
        print("ОЖИДАЕМОЕ: откат не зафиксирован, другие коды не менялись — OK")
        return 0
    print("ОЖИДАЕМОЕ: откат/изменения найдены — расхождение с ожиданием, проверить!")
    return 1


if __name__ == "__main__":
    sys.exit(main())
