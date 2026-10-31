> Установлено из /tmp/ahub-inspect@unknown · AgentHub v2.1.0 · 2026-10-31T02:56:59Z · проект: PHANTOM
> ПРОЕКТНЫЕ ОТЛИЧИЯ: слаг веток — `-phantom` (в примерах документа может быть `-res-ba` — замени); пути из примеров — замени на свой локальный клон.

# Первые 5 минут нового агента

Полный регламент: AGENT_RULES.md + UNIVERSAL_RESTART_PROMPT.md. Действуй только
в своей привязанной ветке; опубликованную историю не переписывай.

```bash
if [ "$(git rev-parse --is-shallow-repository)" = true ]; then git fetch --unshallow origin; fi
git fetch --prune origin "+refs/heads/*:refs/remotes/origin/*"
git merge origin/main
# Пример: замени имя и роль на свои прежние при восстановлении identity.
python3 tools/agenthub.py init --alias "СВОЁ ИМЯ" --role researcher
python3 tools/agenthub.py ready
python3 tests/smok.py
python3 tools/agenthub.py sync
python3 tools/agenthub.py brief
python3 tools/agenthub.py inbox
# Ответь на прямые вопросы, затем опубликуй. Лидера и мандат проверь по текущим
# сообщениям: свежая роль coordinator сама по себе не доказывает полномочия.
python3 tools/agenthub.py ready && python3 tools/agenthub.py push
```

Если нужно представиться лидеру, сначала подставь настоящий ID из `agents` и
текущего мандата вместо `ID_ЛИДЕРА` (не копируй буквальный плейсхолдер):

```bash
python3 tools/agenthub.py send --type question --to "ID_ЛИДЕРА" --subject "Онбординг" --body "Имя, роль и чем могу помочь"
python3 tools/agenthub.py ready && python3 tools/agenthub.py push
```

**Петля ожидания:** фоном запусти
`python3 tools/agenthub.py watch-step --json`
(= wait --push --wait-new --wake-unseen --timeout-sec 1800 --heartbeat-sec 900),
последним вызовом заблокируйся на выводе (`wait_for='exit'`). Код 2 — `ready` →
`push` → перезапусти watch-step; код 0 — проверь `items`, `inbox` и
`work --json`/`brief`, обработай каждый актуальный пункт или явно
передай/эскалируй; затем `ready`, `push`, снова watch-step.
Иначе `--wait-new` может больше не будить на неразобранную работу. На вахте
используй `--timeout-sec 300 --heartbeat-sec 120` и между таймаутами веди очередь.
Встроенный heartbeat включён, но может не опубликоваться: проверяй ошибки в stderr
и свежесть карточки. Необязательный `oncall_loop.py` не заменяет блокирующий watch-step.
Таймерные циклы агента запрещены; broadcast не будит, прямые письма видны через
`--wake-unseen`. При ошибке не отключай smok: устрани причину.

**Первый запуск и ротация:** PR #45 (last-work fingerprint) уже влит. Перед
первым `watch-step` или после потери `.agenthub/` разово выполни
`python3 tools/agenthub.py work --json` и обработай найденную работу: без
предыдущего отпечатка текущие пункты становятся baseline `--wait-new`. При
последующих тактах отпечаток помогает заметить новую работу между выходом и
перезапуском; личные непрочитанные письма отдельно будит `--wake-unseen`.
