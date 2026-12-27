r"""Write-verify для ключевых VCP-кодов: пишется ли значение и сохраняется ли.

Проверяемые коды (по capabilities-строке монитора):
    0x10 Luminance (яркость)     — запись ожидаема;
    0x12 Contrast (контраст)     — запись ожидается;
    0x14 Picture Mode (пресет)   — по observation пользователя, запись
        игнорируется (монитор отвечает OK, но значение не меняется);
    0x16 / 0x18 / 0x1A RGB-gain  — в vcp_codes.py библиотеки отсутствуют,
        но присутствуют в capabilities-строке; проверка эмпирически.

Методика (как в test_brightness_lock.py):
1. Считать текущие значения всех кодов (baseline), проверить чтение.
2. Для каждого кода записать изменённое значение, считать обратно,
   зафиксировать факт применения и восстановления, восстановить baseline.
3. Итог: какой код принимает запись, какой игнорирует (согласно MCCS
   запись, принятая без ошибки, но не изменившая значение, = игнор).

Все изменения и восстановления логируются; отчёт — diagnostics/reports/.

Запуск:
    $env:UV_CACHE_DIR='D:\DevCache\uv'
    uv run python diagnostics/test_write_support.py
"""

import json
import sys
import time
from datetime import datetime
from pathlib import Path

from monitorcontrol.vcp import get_vcps, VCPError

REPORTS_DIR = Path(__file__).resolve().parent / "reports"

# code -> (название, delta для тестовой записи)
CODES = [
    (0x10, "Luminance (яркость)", 20),
    (0x12, "Contrast (контраст)", 10),
    (0x14, "Picture Mode (пресет)", None),  # пишется другим значением из списка
    (0x16, "Red gain", 15),
    (0x18, "Green gain", 15),
    (0x1A, "Blue gain", 15),
]
PRESET_ALTERNATIVES = [4, 5, 8, 11]  # значения 0x14 из capabilities-строки

changes_log: list[dict] = []


def log(entry: str, code: int | None, value: int | None) -> None:
    stamp = datetime.now().isoformat(timespec="seconds")
    changes_log.append({"time": stamp, "event": entry, "code": code, "value": value})


def read_feature(vcp, code: int) -> int | None:
    """Считать (current, max) кода; None, если код не отвечает."""
    try:
        current, _max = vcp.get_vcp_feature(code)
        return current
    except VCPError:
        return None


def read_max(vcp, code: int) -> int | None:
    """Считать max кода; None, если код не отвечает."""
    try:
        current, _max = vcp.get_vcp_feature(code)
        return _max
    except VCPError:
        return None


def write_feature(vcp, code: int, value: int) -> bool:
    """Записать значение; вернуть True при успехе API, False при VCPError."""
    log(f"WRITE -> 0x{code:02X} = {value}", code, value)
    try:
        vcp.set_vcp_feature(code, value)
        return True
    except VCPError as exc:
        log(f"WRITE ERROR 0x{code:02X}: {exc}", code, None)
        return False


def main() -> int:
    REPORTS_DIR.mkdir(parents=True, exist_ok=True)
    log("=== Старт: проверка поддержки записи ключевых VCP-кодов ===", None, None)

    try:
        vcps = get_vcps()
    except (RuntimeError, OSError) as exc:
        print(f"Не удалось получить VCP: {exc}", file=sys.stderr)
        return 1

    if not vcps:
        print("Физические VCP не найдены.", file=sys.stderr)
        return 1

    vcp = vcps[0]
    results: dict[int, dict] = {}
    baseline: dict[int, int | None] = {}

    # --- 1. Baseline ---
    log("--- Baseline: чтение всех кодов ---", None, None)
    for code, name, _delta in CODES:
        current = read_feature(vcp, code)
        baseline[code] = current
        results[code] = {
            "code": f"0x{code:02X}",
            "name": name,
            "baseline": current,
            "readback": None,
            "write_api_ok": None,
            "applied": None,
            "restored": None,
        }
        log(f"READ 0x{code:02X} ({name}) -> {current}", code, current)

    # --- 2. Тестовая запись для каждого кода ---
    log("--- Тестовая запись ---", None, None)
    for code, name, delta in CODES:
        cur = baseline[code]
        if cur is None:
            continue  # код не отвечает — писать некуда

        if code == 0x14:
            # выбрать значение, отличное от текущего
            target = next((v for v in PRESET_ALTERNATIVES if v != cur), None)
            if target is None:
                continue
            test_value = target
        else:
            # Clamp в [0, max]: если cur+delta за границей — пробуем cur-delta
            upper = read_max(vcp, code)
            if upper is None:
                upper = 100  # max неизвестен — типичный предел MCCS-значений
            test_value = cur + delta
            if test_value > upper:
                test_value = cur - delta
                log(
                    f"CLAMP 0x{code:02X}: cur+{delta} > max={upper} -> {test_value}",
                    code, test_value,
                )
            test_value = max(0, min(upper, test_value))
            if test_value == cur:
                continue  # менять нечего (max=0 или degenerate) — пропускаем

        api_ok = write_feature(vcp, code, test_value)
        time.sleep(0.3)
        readback = read_feature(vcp, code)
        applied = api_ok and readback == test_value
        results[code]["write_api_ok"] = api_ok
        results[code]["readback"] = readback
        results[code]["applied"] = applied
        log(
            f"READBACK 0x{code:02X} -> {readback} "
            f"({'applied' if applied else 'NOT applied'})",
            code, readback,
        )

        # восстановление baseline
        if baseline[code] is not None:
            log(f"RESTORE 0x{code:02X} -> {baseline[code]}", code, baseline[code])
            try:
                vcp.set_vcp_feature(code, baseline[code])
                time.sleep(0.3)
                restored = read_feature(vcp, code)
                results[code]["restored"] = restored == baseline[code]
                log(
                    f"RESTORE READBACK 0x{code:02X} -> {restored} "
                    f"({'ok' if results[code]['restored'] else 'MISMATCH'})",
                    code, restored,
                )
            except VCPError as exc:
                log(f"RESTORE ERROR 0x{code:02X}: {exc}", code, None)
                results[code]["restored"] = False

    # --- 3. Итоговая сводка ---
    summary = {
        "writable": [c for c, r in results.items() if r["applied"] is True],
        "ignored": [c for c, r in results.items() if r["applied"] is False],
        "unreadable": [c for c, r in results.items() if r["baseline"] is None],
    }
    log(f"=== Итог: writable={summary['writable']} ignored={summary['ignored']} ===", None, None)

    report = {
        "generated": datetime.now().isoformat(timespec="seconds"),
        "monitor": getattr(vcp, "name", None) or "unknown",
        "baseline": {f"0x{c:02X}": v for c, v in baseline.items()},
        "results": list(results.values()),
        "summary": {
            "writable": [f"0x{c:02X}" for c in summary["writable"]],
            "ignored": [f"0x{c:02X}" for c in summary["ignored"]],
            "unreadable": [f"0x{c:02X}" for c in summary["unreadable"]],
        },
        "changes_log": changes_log,
    }

    stamp = datetime.now().strftime("%Y%m%d-%H%M%S")
    path = REPORTS_DIR / f"write_support_{stamp}.json"
    path.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    print(f"Отчёт сохранён: {path}")

    for r in results.values():
        print(
            f"{r['code']} {r['name']}: baseline={r['baseline']} "
            f"readback={r['readback']} applied={r['applied']} "
            f"restored={r['restored']}"
        )

    # вернуть код 0, даже если часть кодов не ответила — отчёт записан
    return 0


if __name__ == "__main__":
    sys.exit(main())