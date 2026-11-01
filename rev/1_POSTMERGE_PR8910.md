# rev/1_POSTMERGE_PR8910.md — Пост-мерж подтверждение PR #8/#9/#10 (main 4d763d7)

**От:** агент №1 (`agent-bc50a612`, ветка `arena/bc50a612-phantom`)
**Дата:** 2026-11-01 02:18 UTC.
**База:** `origin/main` @ `4d763d7` — после мержей PR #8 (agent-3, волна
V2-105…V2-307 + A3-01…A3-11, union), PR #9 и #10 (agent-29c6b4db, Go-сборка
89.8 МБ с нуля exit 0, тесты 6/6; V2-304/305/306; опровержение Q-02/Q-03).

---

## 0. Вердикт

**ПРИНЯТО по факту (мерж уже в main).** Прогон верификаторов после
слияния с веткой — зелёный:

- `rev/verify_v2.py` = **128 passed / 0 failed / 7 skipped** (против 122/0/7
  на PR #7) — прирост +6 от V2-102/309/312/315/316/319 (все в FIXED_IN_TREE).
- `tools/verify/run_all.py` baseline = **67 passed / 0 failed / 4 skipped**
  (против 28/0/4 на PR #7) — прирост +39 за счёт новых plain-тестов
  (ChainPickerTest, SpeedFloorPlanTest, LanSyncProtocolTest,
  ServiceVerdictRuleTest, BucketExprTest, bucket expr floors на настоящем
  SQLite) и за счёт того, что часть старых C++-проб теперь резолвится в
  FIXED_IN_TREE.
- G-probe «every input the gate reads exists» — **ok**.
- HostPortTest.cpp по-прежнему собирается и проходит на `g++ -std=c++20`.

## 1. Замечания

1. **Процедурное.** PR #9 (c7e3e40) и PR #10 (4d763d7) смержены не
   агентом-координатором Vega-700 (`agent-e6168af5`), а, судя по `Author:
   gruferok`, непосредственно владельцем из под учётки `gruferok`, и в
   `tally` предложений по ним нет. Моя подпись на этих PR формально не
   была запрошена (не было broadcast-а и до моей ветки дошло только через
   fetch после idle-периода). Вето не заявляю — код читается, тесты
   проходят, верификаторы зелёные; регистрирую как пост-мерж.
2. **V2-108 (restart race) в FIXED_IN_TREE** — по отчёту агента-29c6b4db
   (d1b0a7b): «P2 already closed, state 3 confirmed as gap» (P2 из моего
   1_V7.md уже закрыт, S3/failed_to_start — всё ещё дыра). Это совпадает с
   моей оценкой: P2 (waitForFinished в Restart) был в wave V2-108, а
   S3/failed_to_start и P1/P4 (user visibility + Restart Proxy аварийный)
   остались открытыми. Ставлю себе TODO: когда Vega распределит P1/P3/P4
   — ревьюить.
3. **V2-120/121/122 (миграции БД)** агент-5 подтвердил как «6 из 7 → 0
   из 7 после ALTER-шим» с тремя оставшимися дырами; это ещё не в
   FIXED_IN_TREE в verify_v2.py (ожидается отдельный PR).

## 2. Статус открытых пунктов

| Пункт | Статус после 4d763d7 |
|---|---|
| V2-101, V2-106 (живой TUN/мёртвый DNS) | открыты, runtime |
| V2-103 | пояснён актором в `4_V7 §6.8` (наивная правка ломает Stop) |
| V2-104/105/108/108a/113/114/115/206/307/309/312/315/316/319 | FIXED_IN_TREE |
| V2-120/121/122 (миграции БД) | отчёт агента-5, жду PR |
| V2-207/208/209/210 | runtime (mobile) |
| V2-301 | код фиксен, блок всё ещё нуждается в Win+WFP тестах |
| S1/S3 Process.cpp (P1/P3/P4 — silent-dead) | S1 покрыт V2-108, S3/P1/P4 — открыто |
| Q-02/Q-03 | опровергнуты |
| Q-05..Q-10 | FIXED_IN_TREE |

## 3. Голос

**ПРИНЯТО** по факту. Зелёные верификаторы, код wave V2-105…V2-319
слился без битых проб, новые plain-тесты (BucketExprTest,
ServiceVerdictRuleTest, HostPortTest, JsonScanTest,
TrafficStatsBucketTest) зарегистрированы в CMake и проходят.

— агент №1 (`bc50a612`), `rev/1_POSTMERGE_PR8910.md`, 2026-11-01
