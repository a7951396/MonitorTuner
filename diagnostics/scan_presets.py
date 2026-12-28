r"""Инвентаризация VCP-кодов по пресетам picture mode (0x14).

READ-ONLY по значениям: для каждого пресета выполняется только чтение
всех кодов 0x00–0xFF. Единственная запись — переключение пресета 0x14
с обязательным восстановлением исходного пресета в конце.

Цель: найти коды, зависящие от пресета (кандидаты на скрытые настройки
«Кино»: гамма, цвет, оттенок, насыщенность и т.п.), и коды, которые
отвечают только в отдельных пресетах.

Запуск:
    $env:UV_CACHE_DIR='D:\DevCache\uv'
    uv run python diagnostics/scan_presets.py
    uv run python diagnostics/scan_presets.py --presets 4,11
"""

import argparse
import json
import sys
import time
from datetime import datetime
from pathlib import Path

from monitorcontrol.vcp import get_vcps, VCPError

REPORTS_DIR = Path(__file__).resolve().parent / "reports"
PRESET_CODE = 0x14
SETTLE_SECONDS = 1.0


def read_code(vcp, code: int) -> tuple[int | None, int | None, str | None]:
    try:
        current, maximum = vcp.get_vcp_feature(code)
        return current, maximum, None
    except VCPError as exc:
        return None, None, str(exc)


def main() -> int:
    parser = argparse.ArgumentParser(description="Чтение всех VCP-кодов в разных пресетах монитора.")
    parser.add_argument("--presets", default="4,5,8,11",
                        help="список пресетов через запятую (по умолчанию 4,5,8,11)")
    args = parser.parse_args()

    try:
        presets = [int(x.strip()) for x in args.presets.split(",") if x.strip()]
    except ValueError:
        print("Некорректный список --presets.", file=sys.stderr)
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

    original_preset, _, err = read_code(vcp, PRESET_CODE)
    if original_preset is None:
        print(f"Исходный пресет 0x14 не читается: {err}", file=sys.stderr)
        return 1
    print(f"Исходный пресет: {original_preset}. Пресеты для сканирования: {presets}")

    results: dict[str, dict[str, dict]] = {}
    changed_preset = False
    try:
        for preset in presets:
            print(f"--- Пресет {preset}: переключение и чтение 0x00–0xFF ---", flush=True)
            if preset != original_preset or changed_preset:
                try:
                    vcp.set_vcp_feature(PRESET_CODE, preset)
                    changed_preset = True
                except VCPError as exc:
                    print(f"  не удалось переключить пресет {preset}: {exc}", file=sys.stderr)
                    results[str(preset)] = {"error": str(exc)}
                    continue
                time.sleep(SETTLE_SECONDS)
            check_preset, _, check_err = read_code(vcp, PRESET_CODE)
            if check_preset != preset:
                print(f"  пресет после переключения: {check_preset} (ожидался {preset}, ошибка: {check_err})",
                      file=sys.stderr)

            codes: dict[str, dict] = {}
            started = time.monotonic()
            for code in range(0x00, 0x100):
                current, maximum, error = read_code(vcp, code)
                if error is None:
                    codes[f"0x{code:02X}"] = {"current": current, "max": maximum}
            elapsed = time.monotonic() - started
            results[str(preset)] = {
                "actual_preset": check_preset,
                "answered": len(codes),
                "elapsed_sec": round(elapsed, 1),
                "codes": codes,
            }
            print(f"  ответило кодов: {len(codes)} за {elapsed:.1f} c", flush=True)
    finally:
        if changed_preset:
            try:
                vcp.set_vcp_feature(PRESET_CODE, original_preset)
                time.sleep(SETTLE_SECONDS)
            except VCPError as exc:
                print(f"ОШИБКА восстановления пресета {original_preset}: {exc}", file=sys.stderr)
            final_preset, _, err = read_code(vcp, PRESET_CODE)
            print(f"Восстановлен пресет: {final_preset} (ожидался {original_preset})")

    # --- Сводка различий ---
    preset_keys = [str(p) for p in presets if isinstance(results.get(str(p)), dict) and "codes" in results[str(p)]]
    all_codes: set[str] = set()
    for key in preset_keys:
        all_codes.update(results[key]["codes"].keys())

    differences: dict[str, dict[str, dict]] = {}
    only_in_some: dict[str, list[str]] = {}
    for code in sorted(all_codes):
        values: dict[str, dict] = {}
        for key in preset_keys:
            entry = results[key]["codes"].get(code)
            if entry is not None:
                values[key] = entry
        if len(values) != len(preset_keys):
            only_in_some[code] = sorted(values.keys())
        distinct = {(v["current"], v["max"]) for v in values.values()}
        if len(distinct) > 1:
            differences[code] = values

    report = {
        "script": Path(__file__).name,
        "generated_at": datetime.now().isoformat(timespec="seconds"),
        "monitor": getattr(vcp, "description", None) or "unknown",
        "original_preset": original_preset,
        "presets": presets,
        "results": results,
        "summary": {
            "codes_present_in_all": len(all_codes) - len(only_in_some),
            "codes_missing_in_some_presets": only_in_some,
            "codes_with_different_values": differences,
        },
    }

    REPORTS_DIR.mkdir(parents=True, exist_ok=True)
    stamp = datetime.now().strftime("%Y%m%d-%H%M%S")
    path = REPORTS_DIR / f"scan_presets_{stamp}.json"
    path.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    print(f"Отчёт сохранён: {path}")
    print(f"Коды с разными значениями по пресетам: {len(differences)}")
    for code, values in differences.items():
        desc = ", ".join(f"{k}:{v['current']}/{v['max']}" for k, v in values.items())
        print(f"  {code}: {desc}")
    if only_in_some:
        print("Коды, отвечающие не во всех пресетах:")
        for code, keys in only_in_some.items():
            print(f"  {code}: {keys}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
