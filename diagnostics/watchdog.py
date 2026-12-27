r"""Watchdog: запись яркости и наблюдение за откатом прошивки.

Гипотеза (со слов пользователя): запись яркости через VCP применяется,
но прошивка монитора с задержкой возвращает значение к пресетному.
Ранние тесты читали back за SETTLE_SECONDS=1.0 и откат не успевали
поймать. Этот скрипт пишет тестовое значение и в течение нескольких
минут опрашивает ключевые коды, строя таймлайн всех изменений.

Коды наблюдения:
    0x10 Luminance (яркость)     — главный объект теста;
    0x12 Contrast, 0x14 Picture Mode,
    0x16/0x18/0x1A RGB-gain      — контрольные (побочные эффекты).

Методика:
1. Считать baseline всех кодов (защита: всё возвращается к нему в конце).
2. Записать тестовое значение яркости (по умолчанию 80, T0).
3. Опрос всех кодов с заданным интервалом в течение --duration секунд,
   зафиксировать каждый переход значения (таймлайн).
4. Восстановить baseline, ещё раз опросить в течение --verify секунд,
   чтобы отловить возможный откат и самого baseline.
5. Отчёт с таймлайном — diagnostics/reports/.

Запуск:
    $env:UV_CACHE_DIR='D:\DevCache\uv'
    uv run python diagnostics/watchdog.py
    # короче: uv run python diagnostics/watchdog.py --duration 120
"""

import argparse
import json
import re
import sys
import time
from datetime import datetime
from pathlib import Path

from monitorcontrol.vcp import get_vcps, VCPError

REPORTS_DIR = Path(__file__).resolve().parent / "reports"

# Коды наблюдения: code -> (название, является ли целью теста)
WATCH_CODES = [
    (0x10, "Luminance (яркость)", True),
    (0x12, "Contrast", False),
    (0x14, "Picture Mode", False),
    (0x16, "Red gain", False),
    (0x18, "Green gain", False),
    (0x1A, "Blue gain", False),
]

DEFAULT_WRITE_VALUE = 80  # тестовая яркость (baseline=55, видимая разница)


def main() -> int:
    parser = argparse.ArgumentParser(description="Watchdog отката яркости прошивкой монитора.")
    parser.add_argument("--duration", type=int, default=180,
                        help="длительность наблюдения после записи, секунд (по умолчанию 180)")
    parser.add_argument("--interval", type=float, default=3.0,
                        help="интервал опроса, секунд (по умолчанию 3.0)")
    parser.add_argument("--verify", type=int, default=30,
                        help="длительность проверки после восстановления baseline, секунд (по умолчанию 30)")
    parser.add_argument("--write-value", type=int, default=DEFAULT_WRITE_VALUE,
                        help=f"тестовое значение яркости (по умолчанию {DEFAULT_WRITE_VALUE})")
    args = parser.parse_args()

    if args.duration <= 0 or args.interval <= 0 or args.verify < 0:
        print("Некорректные параметры (duration/interval/verify).", file=sys.stderr)
        return 2

    try:
        vcps = get_vcps()
    except (RuntimeError, OSError) as exc:
        print(f"Не удалось получить VCP: {exc}", file=sys.stderr)
        return 1

    if not vcps:
        print("Физические VCP не найдены.", file=sys.stderr)
        return 1

    vcp = vcps[0]
    timeline: list[dict] = []  # все события с абсолютным временем
    samples: list[dict] = []   # компактные срезы значений
    baseline: dict[int, int | None] = {}
    last_seen: dict[int, int | None] = {}

    def log(event: str, code: int | None, value: int | None) -> None:
        timeline.append({
            "time": datetime.now().isoformat(timespec="milliseconds"),
            "t_offset_sec": round(time.monotonic() - t0, 3),
            "event": event, "code": code, "value": value,
        })

    def read_feature(code: int) -> int | None:
        try:
            current, _max = vcp.get_vcp_feature(code)
            return current
        except VCPError:
            return None

    def poll_once(phase: str) -> None:
        """Опросить все коды, записать сэмпл и все переходы значений."""
        row = {"t_offset_sec": round(time.monotonic() - t0, 3), "values": {}}
        for code, name, _is_target in WATCH_CODES:
            value = read_feature(code)
            row["values"][f"0x{code:02X}"] = value
            if last_seen.get(code) != value:
                prev = last_seen.get(code)
                log(f"{phase}: 0x{code:02X} ({name}) {prev} -> {value}", code, value)
                last_seen[code] = value
        samples.append(row)

    t0 = time.monotonic()
    log("=== Старт watchdog: запись яркости и наблюдение ===", None, None)

    # --- 1. Baseline ---
    for code, name, _is_target in WATCH_CODES:
        baseline[code] = read_feature(code)
        last_seen[code] = baseline[code]
        log(f"BASELINE 0x{code:02X} ({name}) -> {baseline[code]}", code, baseline[code])

    # --- 2. Тестовая запись яркости ---
    if baseline.get(0x10) is None:
        print("0x10 не читается — тест невозможен.", file=sys.stderr)
        return 1
    if baseline[0x10] == args.write_value:
        print(f"Baseline яркости ({baseline[0x10]}) совпадает с --write-value; "
              "выбери другое значение.", file=sys.stderr)
        return 2

    log(f"WRITE 0x10 -> {args.write_value} (T0={round(time.monotonic() - t0, 3)}s)", 0x10, args.write_value)
    try:
        vcp.set_vcp_feature(0x10, args.write_value)
    except VCPError as exc:
        log(f"WRITE ERROR 0x10: {exc}", 0x10, None)
        # даже при ошибке записи продолжаем наблюдать baseline
    # мгновенная проверка применения
    immediate = read_feature(0x10)
    log(f"IMMEDIATE READBACK 0x10 -> {immediate} "
        f"({'applied' if immediate == args.write_value else 'NOT applied'})",
        0x10, immediate)

    # --- 3. Наблюдение ---
    print(f"Наблюдение {args.duration} c с интервалом {args.interval} c...")
    t_write = time.monotonic()
    deadline = t_write + args.duration
    poll_count = 0
    while time.monotonic() < deadline:
        poll_once("poll")
        poll_count += 1
        # прогресс раз в ~15 секунд
        if poll_count % max(1, round(15 / args.interval)) == 0:
            print(f"  ... {round(time.monotonic() - t_write, 1)} c")
        time.sleep(args.interval)
    print(f"Наблюдение завершено: {poll_count} опросов.")

    # --- 4. Восстановление baseline ---
    for code, name, _is_target in WATCH_CODES:
        if baseline[code] is None:
            continue
        log(f"RESTORE 0x{code:02X} ({name}) -> {baseline[code]}", code, baseline[code])
        try:
            vcp.set_vcp_feature(code, baseline[code])
        except VCPError as exc:
            log(f"RESTORE ERROR 0x{code:02X}: {exc}", code, None)
    time.sleep(0.5)
    poll_once("post-restore")

    # --- 5. Проверка устойчивости baseline ---
    if args.verify > 0:
        print(f"Проверка устойчивости baseline {args.verify} c...")
        verify_deadline = time.monotonic() + args.verify
        while time.monotonic() < verify_deadline:
            poll_once("verify")
            time.sleep(args.interval)

    # --- Итоговая сводка ---
    summary = {
        "brightness_reverted": None,
        "brightness_revert_delay_sec": None,
        "brightness_revert_target": None,
        "other_codes_changed": [],
    }
    # ищем откат яркости: переход из test-значения в другое,
    # зафиксированный опросом ДО собственного RESTORE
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
    if write_t is not None and baseline.get(0x10) is not None:
        # переходы 0x10, зафиксированные опросом (WRITE/RESTORE сами по себе не считаем)
        observed = [
            ev for ev in timeline
            if ev["code"] == 0x10
            and ev["event"].startswith(("poll:", "verify:", "post-restore:"))
            and (restore_t is None or ev["t_offset_sec"] < restore_t)
        ]
        # откат = переход, где prev == записанное значение, а new != записанного
        reverts = []
        for ev in observed:
            m = re.search(r"(\d+) -> (\d+)\s*$", ev["event"])
            if not m:
                continue
            prev, new = int(m.group(1)), int(m.group(2))
            if prev == args.write_value and new != args.write_value:
                reverts.append((ev["t_offset_sec"], new))
        if reverts:
            t_revert, target = reverts[0]
            summary["brightness_reverted"] = True
            summary["brightness_revert_delay_sec"] = round(t_revert - write_t, 3)
            summary["brightness_revert_target"] = target
        else:
            summary["brightness_reverted"] = False
        # другие коды, менявшиеся после записи (по данным опроса)
        changed_codes = {
            ev["code"] for ev in timeline
            if ev["code"] not in (None, 0x10)
            and ev["t_offset_sec"] > write_t
            and ev["event"].startswith(("poll:", "verify:", "post-restore:"))
        }
        summary["other_codes_changed"] = [f"0x{c:02X}" for c in sorted(changed_codes)]

    log(f"=== Итог: {summary} ===", None, None)

    report = {
        "generated": datetime.now().isoformat(timespec="seconds"),
        "monitor": getattr(vcp, "name", None) or "unknown",
        "params": {
            "write_value": args.write_value,
            "duration_sec": args.duration,
            "interval_sec": args.interval,
            "verify_sec": args.verify,
        },
        "baseline": {f"0x{c:02X}": v for c, v in baseline.items()},
        "summary": summary,
        "samples": samples,
        "timeline": timeline,
    }

    stamp = datetime.now().strftime("%Y%m%d-%H%M%S")
    path = REPORTS_DIR / f"watchdog_{stamp}.json"
    path.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    print(f"Отчёт сохранён: {path}")
    print(f"Откат яркости: {summary['brightness_reverted']} "
          f"(задержка: {summary['brightness_revert_delay_sec']} c)")

    return 0


if __name__ == "__main__":
    sys.exit(main())