# tools/verify

Проверки, которые не являются юнит-тестами: связность плана, наличие дефектов в коде, поведение тулчейнов.

```
python3 tools/verify/run_all.py                    # план + дефекты на месте + тулчейны
python3 tools/verify/run_all.py --expect=fixed     # после правок: дефектов быть не должно
python3 tools/verify/run_all.py --only=A|B|C       # одна группа
python3 tools/verify/run_all.py --verbose
```

Группы: **A** — сам план (ссылки `файл:строка`, парность fences, суммы оценок, покрытие ID, пути, отсутствие
ручных чек-листов); **B** — маркеры дефектов в коде (baseline) или их отсутствие (`--expect=fixed`);
**C** — то, что требует настоящего инструментария: `go test`/`go vet` для `go/`, `cmake`, `protoc` +
`protoc-gen-go`.

Правило и карта сценариев: `DOCUMENTATION/VERIFICATION.md`.
