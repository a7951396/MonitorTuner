r"""Write-тест: проверка блокировки яркости в picture modes (VCP 0x14).

Гипотеза (из observation пользователя): в пресетах Movie/Game яркость
заблокирована и после смены пресета возвращается к заводскому значению.

Для каждого пресета из capabilities-строки 0x14 (4, 5, 8, 11):
1. Установить пресет (set_vcp_feature 0x14).
2. Прочитать яркость (0x10) — зафиксировать, не сбросилась ли она.
3. Попытаться записать яркость (текущее + 20, не выше max).
4. Считать яркость обратно: применён ли запрос и сохранился ли.
5. Записать результат в отчёт.

После цикла восстановить исходные яркость и пресет, проверить чтение.
Все изменения и восстановления логируются; отчёт — diagnostics/reports/.

Запуск:
    $env:UV_CACHE_DIR='D:\DevCache\uv'
    uv run python diagnostics/test_brightness_lock.py
"""

import json
import sys
import time
from datetime import datetime
from pathlib import Path

from monitorcontrol.vcp import get_vcps, VCPError

REPORTS_DIR = Path(__file__).resolve().parent / "reports"

PRESETS = [4, 5, 8, 11]
BRIGHTNESS_DELTA = 20
PRESET_CODE = 0x14
BRIGHTNESS_CODE = 0x10
SETTLE_SECONDS = 1.0


def read_feature(vcp, code):
    """Чтение (current, max) с логированием ошибок."""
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

    # Исходное состояние — его восстановим в конце.
    base_brightness, brightness_max = read_feature(vcp, BRIGHTNESS_CODE)
    base_preset, _ = read_feature(vcp, PRESET_CODE)
    print(f"Исходное состояние: яркость={base_brightness}, "
          f"пресет={base_preset}, max яркости={brightness_max}")

    changes_log = []  # каждая запись — фактически выполшенная запись в монитор

    def remember_write(action, code, value, ok, error=None):
        changes_log.append({
            "action": action, "code": hex(code), "value": value,
            "ok": ok, "error": error,
            "time": datetime.now().isoformat(timespec="seconds"),
        })

    def write_feature(action, code, value):
        """Запись с логированием; не бросает исключение."""
        try:
            vcp.set_vcp_feature(code, value)
            remember_write(action, code, value, True)
            return True
        except VCPError as e:
            remember_write(action, code, value, False, str(e))
            return False

    results = []

    for preset in PRESETS:
        entry = {"preset": preset}

        # 1. Установить пресет.
        entry["preset_write_ok"] = write_feature(f"preset-> {preset}",
                                                 PRESET_CODE, preset)
        time.sleep(SETTLE_SECONDS)

        # 2. Яркость после смены пресета (сбросилась ли?).
        cur, maxv = read_feature(vcp, BRIGHTNESS_CODE)
        entry["brightness_after_preset"] = cur if cur is not None else None
        entry["brightness_read_error"] = None if cur is not None else maxv

        # 3. Попытка изменить яркость на +20 (в пределах max).
        if cur is not None:
            target = min(cur + BRIGHTNESS_DELTA, maxv)
            entry["brightness_write_ok"] = write_feature(
                f"brightness->{target} в пресете {preset}",
                BRIGHTNESS_CODE, target)
            time.sleep(SETTLE_SECONDS)

            # 4. Чтение обратно: применён ли запрос?
            back, back_max = read_feature(vcp, BRIGHTNESS_CODE)
            entry["brightness_after_write"] = back if back is not None else None
            entry["brightness_write_read_error"] = None if back is not None else back_max
            entry["write_applied"] = (back == target) if back is not None else None
            entry["readback_error"] = None if back is not None else back_max

        results.append(entry)
        print(f"Пресет {preset}: яркость после смены={entry['brightness_after_preset']}, "
              f"запись={'ok' if entry['brightness_write_ok'] else 'отклонена'}, "
              f"после записи={entry['brightness_after_write']}")

    # Восстановление исходного состояния.
    if base_brightness is not None:
        write_feature("восстановление яркости", BRIGHTNESS_CODE, base_brightness)
    if base_preset is not None:
        write_feature("восстановление пресета", PRESET_CODE, base_preset)
    time.sleep(SETTLE_SECONDS)

    final_brightness, _ = read_feature(vcp, BRIGHTNESS_CODE)
    final_preset, _ = read_feature(vcp, PRESET_CODE)

    report = {
        "script": Path(__file__).name,
        "generated_at": datetime.now().isoformat(timespec="seconds"),
        "monitor": vcp.description,
        "baseline": {
            "brightness": base_brightness,
            "brightness_max": brightness_max,
            "preset": base_preset,
        },
        "results": results,
        "changes_log": changes_log,
        "restored": {
            "brightness": final_brightness,
            "preset": final_preset,
            "brightness_matches_baseline": final_brightness == base_brightness,
            "preset_matches_baseline": final_preset == base_preset,
        },
    }

    REPORTS_DIR.mkdir(parents=True, exist_ok=True)
    stamp = datetime.now().strftime("%Y%m%d-%H%M%S")
    path = REPORTS_DIR / f"brightness_lock_{stamp}.json"
    path.write_text(json.dumps(report, ensure_ascii=False, indent=2),
                    encoding="utf-8")
    print(f"Отчёт: {path}")
    print(f"Восстановлено: яркость={final_brightness} (совпадает={report['restored']['brightness_matches_baseline']}), "
          f"пресет={final_preset} (совпадает={report['restored']['preset_matches_baseline']})")
    return 0


if __name__ == "__main__":
    sys.exit(main())