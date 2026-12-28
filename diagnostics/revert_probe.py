r"""Быстрый зонд отката значения VCP в текущем пресете монитора.

Назначение: измерить, как прошивка монитора (например, в пресете Movie/Кино)
возвращает записанное через DDC/CI значение яркости (0x10) или контраста (0x12):
через какое время после записи происходит откат и к какому значению.

Методика:
1. Считать исходные 0x10, 0x12, 0x14.
2. Записать тестовое значение в выбранный код (по умолчанию яркость).
3. Часто опрашивать этот код в течение --duration секунд, фиксируя
   все переходы значения с метками времени (T0 — момент записи).
4. Восстановить исходное значение и проверить его устойчивость --verify секунд.

ВНИМАНИЕ: скрипт временно меняет настройку монитора и восстанавливает её в конце.
Отчёт — diagnostics/reports/revert_probe_*.json.

Запуск:
    $env:UV_CACHE_DIR='D:\DevCache\uv'
    uv run python diagnostics/revert_probe.py --value 30
    uv run python diagnostics/revert_probe.py --code contrast --value 70 --duration 10
"""

import argparse
import json
import statistics
import sys
import time
from datetime import datetime
from pathlib import Path

from monitorcontrol.vcp import get_vcps, VCPError

REPORTS_DIR = Path(__file__).resolve().parent / "reports"

CODE_NAMES = {
    0x10: "Luminance (яркость)",
    0x12: "Contrast",
    0x14: "Picture Mode",
}


def main() -> int:
    parser = argparse.ArgumentParser(description="Зонд отката VCP-значения в текущем пресете.")
    parser.add_argument("--code", choices=["brightness", "contrast"], default="brightness",
                        help="какой код тестировать (по умолчанию brightness 0x10)")
    parser.add_argument("--value", type=int, required=True,
                        help="тестовое значение")
    parser.add_argument("--duration", type=float, default=15.0,
                        help="длительность наблюдения после записи, секунд (по умолчанию 15)")
    parser.add_argument("--interval", type=float, default=0.1,
                        help="желаемый период опроса, секунд (по умолчанию 0.1)")
    parser.add_argument("--verify", type=float, default=3.0,
                        help="длительность проверки после восстановления, секунд (по умолчанию 3)")
    parser.add_argument("--preset", type=int, default=None,
                        help="если задан: переключить picture mode 0x14 на время теста "
                             "(исходный пресет восстанавливается в конце)")
    args = parser.parse_args()

    if args.duration <= 0 or args.interval <= 0 or args.verify < 0:
        print("Некорректные параметры (duration/interval/verify).", file=sys.stderr)
        return 2

    code = 0x10 if args.code == "brightness" else 0x12
    code_name = CODE_NAMES[code]

    try:
        vcps = get_vcps()
    except (RuntimeError, OSError) as exc:
        print(f"Не удалось получить VCP: {exc}", file=sys.stderr)
        return 1
    if not vcps:
        print("Физические VCP не найдены.", file=sys.stderr)
        return 1
    vcp = vcps[0]

    def read_value(c: int) -> tuple[int | None, int | None]:
        try:
            current, maximum = vcp.get_vcp_feature(c)
            return current, maximum
        except VCPError:
            return None, None

    t0 = time.monotonic()
    timeline: list[dict] = []
    samples: list[dict] = []
    transitions: list[dict] = []

    def log(event: str, c: int | None, value: int | None) -> None:
        timeline.append({
            "time": datetime.now().isoformat(timespec="milliseconds"),
            "t_offset_sec": round(time.monotonic() - t0, 3),
            "event": event, "code": c, "value": value,
        })

    def read_all_start() -> dict[int, int | None]:
        state: dict[int, int | None] = {}
        for c in (0x10, 0x12, 0x14):
            state[c], _ = read_value(c)
        return state

    baseline = read_all_start()
    log(f"BASELINE 0x{code:02X} ({code_name}) -> {baseline[code]}", code, baseline[code])
    for c in (0x10, 0x12, 0x14):
        log(f"BASELINE 0x{c:02X} ({CODE_NAMES[c]}) -> {baseline[c]}", c, baseline[c])

    original = baseline[code]
    if original is None:
        print(f"0x{code:02X} не читается — тест невозможен.", file=sys.stderr)
        return 1
    _cur, maximum = read_value(code)
    if maximum is not None and not (0 <= args.value <= maximum):
        print(f"--value {args.value} вне диапазона 0..{maximum}.", file=sys.stderr)
        return 2
    if args.value == original:
        print(f"Исходное значение ({original}) совпадает с --value; выбери другое.", file=sys.stderr)
        return 2

    # --- При необходимости переключить пресет на время теста ---
    original_preset = baseline[0x14]
    preset_changed = False
    if args.preset is not None and args.preset != original_preset:
        log(f"SET PRESET 0x14 -> {args.preset}", 0x14, args.preset)
        try:
            vcp.set_vcp_feature(0x14, args.preset)
            preset_changed = True
        except VCPError as exc:
            log(f"SET PRESET ERROR 0x14: {exc}", 0x14, None)
            print(f"Ошибка переключения пресета: {exc}", file=sys.stderr)
            return 1
        time.sleep(1.0)
        preset_now, _ = read_value(0x14)
        log(f"PRESET после переключения: {preset_now}", 0x14, preset_now)

    # --- Запись тестового значения ---
    t_write = time.monotonic()
    log(f"WRITE 0x{code:02X} -> {args.value} (T0={round(t_write - t0, 3)}s)", code, args.value)
    try:
        vcp.set_vcp_feature(code, args.value)
    except VCPError as exc:
        log(f"WRITE ERROR 0x{code:02X}: {exc}", code, None)
        print(f"Ошибка записи: {exc}", file=sys.stderr)
        return 1
    immediate, _ = read_value(code)
    t_immediate = time.monotonic() - t_write
    log(f"IMMEDIATE READBACK 0x{code:02X} -> {immediate} за {t_immediate:.3f} c", code, immediate)

    # --- Наблюдение ---
    last_value = args.value if immediate is None else immediate
    deadline = t_write + args.duration
    poll_times: list[float] = []
    while True:
        now = time.monotonic()
        if now >= deadline:
            break
        value, _ = read_value(code)
        t_sample = time.monotonic() - t_write
        poll_times.append(t_sample)
        samples.append({"t": round(t_sample, 3), "value": value})
        if value is not None and value != last_value:
            transitions.append({
                "phase": "poll", "t": round(t_sample, 3),
                "prev": last_value, "value": value,
            })
            log(f"poll: 0x{code:02X} ({code_name}) {last_value} -> {value} "
                f"(t={t_sample:.3f}s после записи)", code, value)
            last_value = value
        remaining = args.interval - (time.monotonic() - now)
        if remaining > 0:
            time.sleep(remaining)
        if time.monotonic() >= deadline:
            break

    preset_end, _ = read_value(0x14)
    log(f"PRESET после наблюдения: {preset_end}", 0x14, preset_end)

    # --- Восстановление исходного значения ---
    log(f"RESTORE 0x{code:02X} ({code_name}) -> {original}", code, original)
    try:
        vcp.set_vcp_feature(code, original)
    except VCPError as exc:
        log(f"RESTORE ERROR 0x{code:02X}: {exc}", code, None)
    time.sleep(0.5)
    restored, _ = read_value(code)
    log(f"RESTORED READBACK 0x{code:02X} -> {restored}", code, restored)

    restored_preset = preset_end
    if preset_changed:
        log(f"RESTORE PRESET 0x14 -> {original_preset}", 0x14, original_preset)
        try:
            vcp.set_vcp_feature(0x14, original_preset)
        except VCPError as exc:
            log(f"RESTORE PRESET ERROR 0x14: {exc}", 0x14, None)
        time.sleep(0.5)
        restored_preset, _ = read_value(0x14)
        log(f"RESTORED PRESET 0x14 -> {restored_preset}", 0x14, restored_preset)

    if args.verify > 0:
        verify_deadline = time.monotonic() + args.verify
        while time.monotonic() < verify_deadline:
            value, _ = read_value(code)
            t_sample = time.monotonic() - t_write
            if value is not None and value != last_value:
                transitions.append({
                    "phase": "verify", "t": round(t_sample, 3),
                    "prev": last_value, "value": value,
                })
                log(f"verify: 0x{code:02X} ({code_name}) {last_value} -> {value}", code, value)
                last_value = value
            time.sleep(args.interval)

    # --- Сводка ---
    reverts = [tr for tr in transitions if tr["phase"] == "poll"]
    periods = [b - a for a, b in zip(poll_times, poll_times[1:])]
    summary = {
        "code": f"0x{code:02X}",
        "name": code_name,
        "preset": baseline[0x14],
        "tested_preset": args.preset if args.preset is not None else baseline[0x14],
        "preset_after": preset_end,
        "preset_restored": restored_preset,
        "original_value": original,
        "test_value": args.value,
        "immediate_readback": immediate,
        "immediate_delay_sec": round(t_immediate, 3),
        "poll_count": len(poll_times),
        "poll_period_median_sec": round(statistics.median(periods), 3) if periods else None,
        "reverted": bool(reverts),
        "revert_delay_sec": reverts[0]["t"] if reverts else None,
        "revert_target": reverts[0]["value"] if reverts else None,
        "transition_count": len(reverts),
        "restored_readback": restored,
        "restored_ok": restored == original,
        "transitions": transitions,
    }
    log(f"=== Итог: {summary} ===", None, None)

    report = {
        "script": Path(__file__).name,
        "generated": datetime.now().isoformat(timespec="seconds"),
        "params": {
            "code": args.code,
            "value": args.value,
            "duration_sec": args.duration,
            "interval_sec": args.interval,
            "verify_sec": args.verify,
            "preset": args.preset,
        },
        "baseline": {f"0x{c:02X}": v for c, v in baseline.items()},
        "summary": summary,
        "samples": samples,
        "timeline": timeline,
    }

    REPORTS_DIR.mkdir(parents=True, exist_ok=True)
    stamp = datetime.now().strftime("%Y%m%d-%H%M%S")
    path = REPORTS_DIR / f"revert_probe_{stamp}.json"
    path.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")

    print(f"Отчёт сохранён: {path}")
    print(f"Период опроса (медиана): {summary['poll_period_median_sec']} c, опросов: {summary['poll_count']}")
    print(f"Откат: {summary['reverted']}; задержка: {summary['revert_delay_sec']} c; "
          f"цель: {summary['revert_target']}")
    print(f"Восстановлено: {restored} (ok={summary['restored_ok']})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
