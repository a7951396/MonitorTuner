"""Сводка по отчёту зондирования VCP.

Берёт самый свежий JSON из diagnostics/reports/ и печатает компактную
таблицу всех прочитанных кодов (current/max/type/flags) и списки кодов
без ответа / с ошибкой. Только чтение, без записи в монитор.
"""

from __future__ import annotations

import glob
import json
import sys
from pathlib import Path

REPORTS_DIR = Path(__file__).resolve().parent / "reports"


def main() -> int:
    paths = sorted(glob.glob(str(REPORTS_DIR / "*.json")))
    if not paths:
        print("Отчёты не найдены в", REPORTS_DIR)
        return 1

    path = Path(paths[-1])
    data = json.loads(path.read_text(encoding="utf-8"))

    for mon in data.get("monitors", []):
        print(f"=== Монитор #{mon['index']} {mon.get('description')} ===")
        caps = mon.get("capabilities") or ""
        print("capabilities:", caps[:400])
        print()

        probes = mon.get("probes", [])
        ok = [p for p in probes if p["status"] == "ok"]
        nr = [p for p in probes if p["status"] == "no_response"]
        er = [p for p in probes if p["status"] == "error"]

        print(f"Прочитано: {len(ok)} | без ответа: {len(nr)} | ошибки: {len(er)}")
        print()
        print(f"{'код':>6} {'curr':>5} {'max':>5} {'type':>10} {'flags':>18}  комментарий")
        print("-" * 90)
        for p in ok:
            code = p["code"]
            cur = p.get("current")
            mx = p.get("max")
            t = p.get("type")
            fl = p.get("flags")
            fl_str = ""
            if isinstance(fl, int) and fl:
                bits = []
                if fl & 0x01:
                    bits.append("RESERVED")
                if fl & 0x02:
                    bits.append("INTERNAL")
                if fl & 0x04:
                    bits.append("PERSIST")
                if fl & 0x08:
                    bits.append("SOFT")
                fl_str = ",".join(bits)
            print(f"0x{code:02X} {cur if cur is not None else '-':>5} {mx if mx is not None else '-':>5} {t if t is not None else '-':>10} {fl_str or '-':>18}")
        print()

        print("Без ответа (0x00–0xFF, не поддержан):")
        print(" ", " ".join(p["code_hex"] for p in nr))
        if er:
            print()
            print("Ошибки (нетипичный ответ):")
            for p in er:
                print(f"  {p['code_hex']}: {p.get('error')}")

    return 0


if __name__ == "__main__":
    sys.exit(main())
