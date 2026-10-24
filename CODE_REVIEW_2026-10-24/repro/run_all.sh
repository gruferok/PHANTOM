#!/usr/bin/env bash
# PHANTOM code review 2026-10-24 — запуск всех воспроизведений одной командой.
# Запускать из корня репозитория: bash CODE_REVIEW_2026-10-24/repro/run_all.sh
# Требования: python3, g++ (C++20). Go/JDK не нужны и недоступны в песочнице ревью.
set -u
cd "$(dirname "$0")/../.." || exit 1
PC=SOURCE_CODE/pc
OUT=$(mktemp -d)
fail=0

echo "=== 1/4 Парсеры ПК -> телефон (grade-B, Python-порты) ==="
python3 CODE_REVIEW_2026-10-24/repro/repro_parsers.py || fail=1

echo "=== 2/4 Логические модели: LAN-краш, swap-инвариант, extraProcess (grade-B) ==="
python3 CODE_REVIEW_2026-10-24/repro/repro_logic_models.py || fail=1

echo "=== 3/4 Существующие Qt-free тесты ПК настоящим компилятором (grade-A) ==="
g++ -std=c++20 -Wall -Wextra -I$PC $PC/tests/LanSyncProtocolTest.cpp $PC/src/sync/LanSyncProtocol.cpp -o "$OUT/LanSyncProtocolTest" &&
g++ -std=c++20 -Wall -Wextra -I$PC $PC/tests/ChainPickerTest.cpp $PC/src/testing/ChainPicker.cpp -o "$OUT/ChainPickerTest" &&
g++ -std=c++20 -Wall -Wextra -I$PC $PC/tests/SpeedFloorPlanTest.cpp $PC/src/testing/pipeline/SpeedFloorPlan.cpp -o "$OUT/SpeedFloorPlanTest" || fail=1
for t in LanSyncProtocolTest ChainPickerTest SpeedFloorPlanTest; do
  "$OUT/$t" || fail=1
done

echo "=== 4/4 Настоящий PC-парсер LAN на враждебных Content-Length (grade-A) ==="
g++ -std=c++20 -Wall -Wextra -I$PC CODE_REVIEW_2026-10-24/repro/lan_pc_fuzz.cpp $PC/src/sync/LanSyncProtocol.cpp -o "$OUT/lan_pc_fuzz" &&
timeout 10 "$OUT/lan_pc_fuzz" || fail=1

echo
if [ $fail -eq 0 ]; then
  echo "Итог: все баги из BUGS.md воспроизведены, существующие тесты проходят."
else
  echo "Итог: ЧТО-ТО НЕ СОШЛОСЬ (возможно, часть багов уже исправлена — см. вывод выше)."
fi
exit $fail
