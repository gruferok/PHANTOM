# 01. Подтверждённые дефекты (после дедупликации)

Канонический ID → те же находки в ветках. Ссылки `файл:строка` проверены чтением кода на `ae04af3`; путь `mob/` = `SOURCE_CODE/mobile`, `pc/` = `SOURCE_CODE/pc`, `core/` = `SOURCE_CODE/core/server`.

Легенда тяжести: **H** — неверная маршрутизация/краш/потеря конфигурации в обычном сценарии; **M** — заметный отказ в достижимом сценарии; **L** — узкий кейс, гигиена, диагностируемость. Тяжесть — моя переоценка, в скобках — как было в ветках.

---

## A. Стык ПК ↔ телефон: формат ссылок

Все 10 кейсов воспроизведены `CODE_REVIEW_2026-10-24/repro/repro_parsers.py` (grade B, порты) и подтверждены чтением обеих сторон.

| ID | Находки | H | Доказательство | Вердикт |
|---|---|---|---|---|
| V-X01 | a8320772 BUG-X01 | **H** (High) | `pc/src/configs/outbounds/vmess.cpp:104-129` — экспорт URL-формы `vmess://uuid@host:port?...`; `mob/config/.../parse/VmessParser.kt:13-24` — только `base64(JSON)` v2rayN | CONFIRMED |
| V-X02 | a8320772 BUG-X02 | **H** (High) | ПК: схема `wg://` (`wireguard.cpp:240`), приём только `wg://` (`GroupUpdater.cpp:399`), списки через `-` (`wireguard.cpp:181-184` разбор, `:247` экспорт); телефон: `wireguard://` (`WireGuardParser.kt:10`), `address` и `,` (`:18-26`) | CONFIRMED |
| V-X03 | a8320772 BUG-X03 + BUG-X10 | M (Medium) | `pc/src/configs/outbounds/wireguard.cpp:19-29` — `if (val > 0) reserved.append(val)` (`:27`): нули выбрасываются, `[0,5,0] → [5]` | CONFIRMED |
| V-X04 | a8320772 BUG-X04 | M | ПК пишет только `obfs-password` (`hysteria.cpp:221-223`); телефон берёт тип из `obfs=` (`Hysteria2Parser.kt:24-27`), генератор выпускает блок только при непустом типе (`gen/Outbounds.kt:53-59`) → obfs молча теряется | CONFIRMED |
| V-X05 | a8320772 BUG-X05 | M | ПК вставляет диапазон в authority (`hysteria.cpp:237-248`); телефон `parsePort("20000-30000")=null` → отказ всей ссылки (`LinkParser.kt:100-102,172-181`); поле `ServerSpec.serverPorts` (`model/ServerSpec.kt:36`) нигде не заполняется и не выпускается | CONFIRMED |
| V-X06 | a8320772 BUG-X06 | M | ПК экспортирует `plugin`/`uot` (`shadowsocks.cpp:135-140`); `ShadowsocksParser.kt` query не читает вовсе; в модели/генераторе полей нет | CONFIRMED |
| V-X07 | a8320772 BUG-X07 | M | ПК выгружает `zero_rtt_handshake/heartbeat/udp_over_stream` + TLS (`tuic.cpp:76-87`), `upmbps/downmbps/hop_interval` (`hysteria.cpp:226-230`); `TuicParser.kt:24-30` и `Hysteria2Parser.kt:24-27` читают по 2-3 поля, TLS собирается как `Tls(security="tls", sni=…)` без `insecure`/`alpn` → теряется в т.ч. `allowInsecure` | CONFIRMED |
| V-X08 | a8320772 BUG-X08 | L | `pc/src/configs/common/TLS.cpp:191-207` — цепочка `replace`: `"false" → "tls"` ⇒ `enabled = true`; `security=xtls` наоборот не включает TLS; `TLS.cpp:226` — любой `sni` форсит `enabled=true` | CONFIRMED |
| V-X09 | a8320772 BUG-X09 | L | ПК: `insecure=1` → true (`TLS.cpp:206-208`); телефон: `insecure` только `"true"` (`LinkParser.kt:219-234`) | CONFIRMED |

## B. LAN-синхронизация (обе стороны)

| ID | Находки | H | Доказательство | Вердикт |
|---|---|---|---|---|
| V-L01 | 82d41923 REV-05, a8320772 BUG-S03, 6ed9e1af (в X) | **M/H** (Medium) | `mob/sub/.../sync/LanSyncProtocol.kt:250-260`: `length.toIntOrNull()` без проверки неотрицательности; `String(bytes, bodyStart, -1)` → `StringIndexOutOfBoundsException`; в `LanSyncService.kt:372-387` ловится только `IOException` → исключение уходит в `viewModelScope` | CONFIRMED |
| V-L02 | 82d41923 REV-06, a8320772 BUG-S06 (часть) | M | `pc/src/sync/LanSyncProtocol.cpp:24-40` различает `-1` (нет заголовка) и `-2` (нечисло / >16 МиБ), но `ParseResponse` (`:180-200`) любое отрицательное использует как `npos` и ставит `ok = true`; `ParseRequest` (`:118-126`) при этом `-2` отвергает | CONFIRMED (см. поправку к S06 в `02`) |
| V-L03 | 82d41923 REV-07, 6ed9e1af MOB-3 | M | `mob/sub/.../LanSyncService.kt:328-337`: результат `bundleReceiver` (строка «Пакет не применён: …») игнорируется, ответ всегда `200 {"ok":true}`; ПК-получатель на ошибку отвечает `400/500` (`pc/src/sync/LanSyncService.cpp:496-513`), а отправители (`LanSyncService.kt:382-406`, ПК — ветка client) верят статусу | CONFIRMED |
| V-L04 | a8320772 BUG-S01 (ПК-половина) | M/H | `pc/src/configs/import/BundleImporter.cpp:472-490`: при `active:true` `current_route_id` переключается безусловно, хотя комментарий выше (`:472-475`) обещает «never silently re-routes a device that already chose» | CONFIRMED |
| V-L05 | a8320772 BUG-S01 (телефон) | M/H | `mob/app/.../ui/sync/SyncViewModel.kt:111-135` вызывает `importer.apply` напрямую (превью не показывается) и сразу фетчит пришедшие подписки; `BundleImporter.apply` → `setActiveRoute` после коммита (`:58-69`) | CONFIRMED |
| V-L06 | a8320772 BUG-S02, 6ed9e1af X-1 | M | Код из 6 цифр: без счётчика/задержки/ротации — поиск `attempt|lockout|throttle|backoff` по четырём файлам обеих реализаций не даёт совпадений; `IsAuthorized` при `pairingWindowOpen` возвращает true (`LanSyncProtocol.cpp:201-214`, `LanSyncProtocol.kt:89-97`). ПК: служба создаётся один раз (`mainwindow_sync.cpp:91-113`) и `stop()` не вызывается нигде (закрытие диалога — `:123-125`, только `dialog.exec()`) | CONFIRMED |
| V-L07 | 6ed9e1af X-4 | L | `LAN_SYNC.md:45` — 15 с; ПК `LanSyncService.cpp:27` — 15000; телефон `LanSyncService.kt:438` — 20 000 | CONFIRMED |
| V-L08 | 6ed9e1af PC-3 | L | `pc/src/sync/LanSyncService.cpp:259-260` — только `QHostAddress::Broadcast`; телефон перебирает ещё broadcast каждого интерфейса (`LanSyncService.kt:206-219`); `LAN_SYNC.md:41` обещает оба | CONFIRMED |
| V-L09 | 6ed9e1af PC-4, a8320772 BUG-S06 | L | ПК отвечает на `/v1/hello` без кода (`LanSyncService.cpp:441-450`), телефон проверяет код **до** маршрутизации (`LanSyncService.kt:310-320`) | CONFIRMED |
| V-L10 | a8320772 BUG-S06 | L | ПК на любую ошибку парсинга запроса отвечает `400` (`LanSyncService.cpp:414-420`), телефон различает `413` (`LanSyncService.kt:299-309`) | CONFIRMED |
| V-L11 | a8320772 BUG-S06 | L | ПК перепарсивает весь буфер на каждый `readyRead` (`LanSyncService.cpp:382-408`; `onReadyRead` → `handleServerConnection` `:410-417` вызывает `ParseRequest(connection.buffer)` целиком) — квадратично на 16 МиБ; телефон сделал двухфазное чтение (`LanSyncProtocol.kt:188-228`) | CONFIRMED (перформанс) |

## C. ПК: база данных, UI, подписки, обновления

| ID | Находки | H | Доказательство | Вердикт |
|---|---|---|---|---|
| V-P01 | 6ed9e1af PC-1, 2747cb73 C-2, a8320772 BUG-P02 (+ часть) | M (в ветках High/«не баг») | Одно `SQLite::Database db` на `profilesRepo/groupsRepo/routesRepo/settingsRepo` (`DatabaseManager.cpp:76-82`), открыто **без** `OPEN_FULLMUTEX` (`include/database/Database.h:125`). Транзакции `BEGIN IMMEDIATE` идут под **разными** мьютексами репозиториев: `ProfilesRepo.cpp:621,670,718`, `RoutesRepo.cpp:246-254` (под `RoutesRepo::mutex` из `AddRouteProfile`/`UpdateRouteProfiles`), `SettingsRepo` — вовсе без мьютекса. `ProfilesRepo::SaveTraffic` (`:699-711`) делает `db.exec` в новом потоке **без** мьютекса и может попасть внутрь чужой транзакции; `maybeVacuum` (`Database.cpp:145-150`, комментарий на :148) сам признаёт «concurrent transaction … fails VACUUM» | CONFIRMED (уточнено: M, не H — нужен узкий интервал) |
| V-P02 | 6ed9e1af PC-2 | L | `Database.cpp:102-121`: `db.exec("PRAGMA wal_checkpoint(TRUNCATE)")` не читает результат; `busy=1` неотличим от успеха, `maybeCheckpoint` (`:88-95`) при этом обнуляет `writeCount` | CONFIRMED |
| V-P03 | a8320772 BUG-P02, 2747cb73 C-1/U-2 | L/M | `runOnNewThread` создаёт `QThread`+`QTimer` на вызов (`pc/src/global/Utils.cpp:457-483`); вызывается из `SaveTraffic` (`ProfilesRepo.cpp:706`), `SaveBatch` (`:753`), `ProfilesRepo`/UI, `TrafficStatsManager` | CONFIRMED (Low/Medium; «thread exhaustion» не доказан) |
| V-P04 | 2747cb73 C-3/U-1, (a8320772 не выносил) | **H** (High) | `pc/src/ui/mainWindow/TestRunner.cpp:63-83` — `ResultPoller` крутит `tick()` в новом потоке; тик вызывает `mw_->dataViewHtmlGenerator_.addTestProgress()` и `mw_->UpdateDataView()` (`:198-199, 211`, второй поллер — `:265-266, 275`) прямо из этого потока, на UI-поток отправляется только `refresh_proxy_list` | CONFIRMED |
| V-P05 | a8320772 BUG-P01 | **H/M** (Medium) | `GroupUpdater.cpp:1004-1018`: при `sub_clear` профили удаляются **до** `rawUpdater->update(content)` (`:1029`); в diff-режиме нет стража «0 распарсилось»: `updated_order` пуст → `ReplaceProfiles([] + sticky)` (`:1152-1165`) и `del_ids` = все прежние (`:1176-1183`). На телефоне аналогичный страж есть | CONFIRMED |
| V-P06 | a8320772 BUG-S05 | M | `mainwindow_system.cpp:434` — релизы с `api.github.com/repos/throneproj/Throne/releases` (апстрим), `:493` — `DownloadAsset(...)` без сверки хэша/подписи (`HTTPRequestHelper.cpp` не содержит sha256/digest) | CONFIRMED |
| V-P07 | a8320772 BUG-S07, 2747cb73 U-4 | M | `mainwindow_profile_lifecycle.cpp:157-161`, `ui/setting/dialog_basic_settings.cpp:516-530` (`downloadXrayGeoAsset`), вызовы :534 и :540 — `DownloadAsset(url, "geoip.dat"/"geosite.dat")` без SHA256 (в отличие от zapret-бинарей) | CONFIRMED |
| V-P08 | 2747cb73 U-5 | L | жёсткие имена `geoip.dat`/`geosite.dat` независимо от URL (`mainwindow_profile_lifecycle.cpp:115-116,157-161`) | CONFIRMED |
| V-P09 | a8320772 BUG-P03 | L | `pc/src/sys/linux/LinuxCap.cpp:7-10` — `system("pkexec <exe> <args>")` без кавычек; `pc/src/sys/macos/MacOS.cpp:5-8` — путь внутри двойных кавычек osascript | CONFIRMED |
| V-P10 | 2747cb73 P-4 | L | `pc/src/configs/generate.cpp:408-409` — `QDir(QDir::currentPath()).absoluteFilePath("phantom-direct-domains.json")` | CONFIRMED |
| V-P11 | 2747cb73 P-5 | L | `pc/src/configs/zapret/ZapretManager.cpp:206` — `QHostInfo::fromName(server)` синхронно | CONFIRMED |
| V-P12 | 2747cb73 G-2 | L | `pc/src/configs/sub/clash.cpp:22-26` — `catch (...) { i.value = 0; }`: нечисловое значение молча становится 0 | CONFIRMED |
| V-P13 | 2747cb73 G-3 | L | `pc/src/configs/common/utils.cpp:75-110` — незакрытая кавычка/обрыв просто не добавляет токен, без диагностики | CONFIRMED |
| V-P14 | 2747cb73 K-2 | L | профиль+членство в группе пишутся разными statement'ами без общей транзакции (`ProfilesRepo::AddProfileBatch`/`GroupsRepo`) | CONFIRMED (архитектурное) |
| V-P15 | 2747cb73 U-1/C-3 (пересечение с V-P04) | — | дубль | см. V-P04 |

## D. Телефон: маршрутизация, конфиг, LAN, подписки

| ID | Находки | H | Доказательство | Вердикт |
|---|---|---|---|---|
| V-M01 | 82d41923 REV-01 | **H** | `AppPickerScreen.kt:66-70,134-144` (`getInstalledApplications` без фильтра) показывает все установленные приложения, включая сам PHANTOM; `ConfigGenerator.kt:161-169` при `ONLY` пишет список в `include_package`; `AndroidPlatform.kt:79-97` **первым делом** выбрасывает собственный package из include, и если список опустел — уходит в ветку `addDisallowedApplication(exclude + self)`. Итог: «ONLY только PHANTOM» превращается в «весь трафик, кроме PHANTOM» | CONFIRMED (инверсия области захвата) |
| V-M02 | 82d41923 REV-02 | **H** | `RouteViewModel.kt:156-166` — `port = listOfNotNull(value.toIntOrNull())`; `QuickRuleForm.kt:91-96` включает кнопку по `isNotBlank()` (числовая клавиатура длину не ограничивает); `Rules.kt:29-48` правило не проверяет и `buildRuleObject` (`:71-99`) при пустом `port` выпускает только `action`+`outbound`; `core/third_party/sing-box/route/rule/rule_abstract.go:54-57` — `len(allItems)==0 ⇒ Match=true`, т.е. правило становится catch-all | CONFIRMED |
| V-M03 | 6ed9e1af MOB-1 | **H** | `CoreController.kt:128-150` берёт только то, что вернул `ruleSets(names)`; `RuleSetManager.kt:31-52` (`ensure`) скачивает **каждый раз** и возвращает только скачанное в этом вызове (KDoc это прямо разрешает, но единственный вызывающий `PhantomRuntime.kt:85` в DAO не смотрит); `Rules.kt:29-33` правило с отсутствующим rule-set **пропускает** с warning'ом, а warnings уходят только в `events(...)` (`CoreController.kt:146`) → правило молча выпадает, трафик идёт в `final`; URL-значение rule-set не поддержано вообще (`RuleSetCatalog.urlOf` → null, `Rules.kt:54-66` выпускает только `type:"local"`) | CONFIRMED |
| V-M04 | 6ed9e1af MOB-2, a8320772 BUG-M04 | **H/M** | `LinkParser.kt:199-212` нормализует только `""`/`raw`/`h2`/`headerType=http`; `Outbounds.kt:112-124` (`putTransport`) пишет `transport.type` как есть; sing-box принимает только `http,ws,quic,grpc,httpupgrade` (`option/v2ray_transport.go:11`, `:62-64` → `unknown transport type: …`); `VlessParser.kt:12,22` выбирает Xray только для `xhttp` ⇒ `splithttp` (прежнее имя XHTTP) валит старт ядра; на ПК та же логика: `useXrayVless` (`utils.cpp:49-62`) сравнивает `type == "xhttp"` | CONFIRMED |
| V-M05 | 82d41923 REV-03 | M | `RouteEditScreen.kt:71-79` — Save вызывает только `vm.save()` (строка 78); `RouteViewModel.kt:131-140` обновляет БД/rule-set'ы и не трогает `CoreController`; перезапуск есть только в `RouteActivator.kt:12-16` при **смене** активного id, а кнопка активации у активной карточки скрыта (`RouteProfilesScreen.kt:154-158`) → правки активного профиля не применяются к работающему VPN | CONFIRMED |
| V-M06 | 82d41923 REV-04, a8320772 BUG-M02 | M/L | `LinkParser.kt:219-234` заполняет `alpn` и `spx`; `XrayBridge.kt:103-116` (`realitySettings` на :104, `tlsSettings` на :112) не пишет `spiderX` и `alpn`; sing-box-путь ALPN сохраняет (`Outbounds.kt:88-110`, `putTls`), ПК сохраняет оба (`xrayStreamSetting.cpp:62-65,317,352,362`) → потеря только на Xray-мосту телефона | CONFIRMED |
| V-M07 | 6ed9e1af MOB-4 | L | `data/.../PhantomDatabase.kt:39-40` — `version = 2`, `exportSchema = true`, в `data/schemas/app.phantom.data.PhantomDatabase/` только `1.json` | CONFIRMED |
| V-M08 | 6ed9e1af MOB-5, a8320772 BUG-M03 | L | `config/.../gen/Dns.kt:38` — `address.startsWith("local")`; `udp://` не снимается (`:41-48` — схемы `tcp/tls/quic/https/h3`); голый IPv6 режется по последнему `:` → `server=":"`, `server_port=1` (`:61-70`); порт без проверки диапазона | CONFIRMED |
| V-M09 | a8320772 BUG-M01 | L | В мобильных парсерах/модели слово `encryption` отсутствует; `XrayBridge.kt:79` жёстко пишет `"encryption":"none"` | CONFIRMED |
| V-M10 | a8320772 BUG-M05 | L | `SubscriptionFetcher.kt:47-61` — повтор через прокси только при `IOException`, `HTTP 403/451` сразу `Error`; `IdentityResolver.applyUrlParams` (`:73-78`) приклеивает `?a=b` строкой → при `#fragment` параметры уходят во фрагмент | CONFIRMED |
| V-M11 | 2747cb73 M-2, M-3 | L | битый base64 в SIP002 → `null` без диагностики (`ShadowsocksParser.kt:17-25`); `alterId` без проверки диапазона (`VmessParser.kt:46`) | CONFIRMED (minor) |
| V-M12 | a8320772 NOTE-M06 | L (не баг) | `ConfigGenerator.kt:44,49,111` — `UnsupportedServerException("WireGuard не поддерживается…")`, при этом импорт/хранение таких серверов штатные | CONFIRMED как документированное ограничение |

## E. Бандл (BUNDLE_SPEC_V1)

| ID | Находки | H | Доказательство | Вердикт |
|---|---|---|---|---|
| V-B01 | a8320772 BUG-B01 | M | `BundleImporter.kt:282-286` — `idByKey[key] ?: return copy(outbound="proxy")` (вызов :221); предупреждение есть только в `buildPreview` (`:119-125`), а LAN-путь превью не показывает (`SyncViewModel.kt:113-121`) | CONFIRMED |
| V-B02 | a8320772 BUG-B02 | M | `pc/src/configs/export/MobileBundle.cpp:182` — «нельзя ссылкой» только `chain/autoselector/custom/extracore`; телефон разбирает 7 схем (`LinkParser.kt:38-47`), остальные (socks/http/hysteria1/naive/ssh/juicity/trusttunnel/shadowtls) уезжают как `server:<key>` и не создаются на приёмнике | CONFIRMED |
| V-B03 | a8320772 BUG-B03 | L | `BundleImporter.kt:166-170` — `identityId = sub.identity?.let { identityIdByKey[it] }` → неизвестный ключ даёт `null` и затирает прежнюю привязку | CONFIRMED |
| V-B04 | a8320772 BUG-B04 | L | `pc/src/configs/import/BundleImporter.cpp:322,338-341,353` — применяется только `hours > 0`, «выключить автообновление» бандлом нельзя | CONFIRMED |
| V-B05 | a8320772 BUG-B05 | L | `BundleCodec.kt:50` — проверяется только `version > SUPPORTED` (`version: 0` проходит); `RouteSpec.kt:8-16` — все поля с дефолтами (`action="route"`, `outbound="proxy"`) ⇒ правило `{}` становится catch-all через `Rules.kt:71-99` | CONFIRMED |

## F. Ядро Go

| ID | Находки | H | Доказательство | Вердикт |
|---|---|---|---|---|
| V-C01 | a8320772 BUG-C01 | M | `core/server.go:478-483` — старт extra-процесса; провал `startXrayGeneration` (`:485-505`) возвращает ошибку **без** остановки процесса (в отличие от ветки `boxmain.Create` `:508-514`, где `extraProcess->Stop()` есть); `Stop` при `box == nil` выходит раньше (`:586-589`); следующий успешный `Start` перезаписывает глобал (`:478`) | CONFIRMED |
| V-C02 | a8320772 BUG-C02 | M | `server_swap.go:638-656` — страж «слот смотрит в retire-поколение» только в `planSwap` при явном `retire_generation`; `sweepOrphanGenerations` (`:882-920`) удаляет все поколения `< live` (раз в минуту) без проверки слотов; `slot` не объявляет зависимостей (`internal/slot/slot.go`) и кэширует объект | CONFIRMED (через штатный GUI не воспроизводится: `mainwindow_swap.cpp` всегда шлёт `retire_generation`) |
| V-C03 | a8320772 BUG-C03 | L | `internal/xray/gate.go:144-178` — probe-сокеты (`probes`) закрываются `defer` сразу после выбора портов, а цель (порт Xray) занимается лениво при первом соединении; gate-листенеры (`:107-116`) при этом живут всё время — то есть окно есть только у целевого порта | CONFIRMED (низкая вероятность) |
| V-C04 | 6ed9e1af CORE-1, a8320772 BUG-C04 | L | `core/server/dispatch.go:66-73` — `make([]byte, payloadLen)` по `uint32` из провода без капа; `:78` — горутина на запрос без предела; `:153` — `context.Background()`; watchdog `main.go:22-68` паникует при живом heap ≥1.5 ГиБ | CONFIRMED (механизм «watchdog убьёт» требует реальной отдачи ~1.5 ГиБ, иначе только блокирующее чтение) |
| V-C05 | a8320772 BUG-C05 | L | `core/server.go:444-506` — сырые `*in.CoreConfig`, `*in.NeedExtraProcess`, `*in.ExtraProcessPath` вместо `GetX()`; nil-panic ловится `recover` в `dispatch.go:78-96` и превращается в `core panic in …` | CONFIRMED |
| V-C06 | a8320772 BUG-C06 | L | `test_utils/common.go:116-160` — `resMap` ключуется тегом: дублирующиеся теги делят один результат; `test_utils/speedtest_utils.go` — глобальный «текущий» результат на процесс | CONFIRMED (тестовый контур) |

## G. Сборка, дистрибуция, документация

| ID | Находки | H | Доказательство | Вердикт |
|---|---|---|---|---|
| V-D01 | a8320772 BUG-D01 | **H (build)** | `core/.gitignore` содержит `server/gen/*.pb.go`; в `core/server/gen/` только `libcore.proto`; `dispatch.go:4`, `server.go:4` импортируют `ThroneCore/gen`; шага генерации нет ни в скриптах, ни в `BUILD_INSTRUCTIONS.md` | CONFIRMED |
| V-D02 | a8320772 BUG-D02, 6ed9e1af X-2 | **H (build)** | `mobile/app/libs/` — только `.gitignore`; `mobile/core/build.gradle.kts:18` — `api(files("../app/libs/phantomcore.aar"))`; `BUILD_INSTRUCTIONS.md:52` — «готовый … уже включен»; `.gitattributes:4` — `*.aar filter=lfs` (три источника противоречат друг другу) | CONFIRMED |
| V-D03 | a8320772 BUG-D03 | L | `BUILD_INSTRUCTIONS.md:14,49` — «Go 1.22+»; `core/server/go.mod:3` — `go 1.26` | CONFIRMED |
| V-D04 | a8320772 BUG-D04 | M (build) | `pc/cmake/myproto.cmake:3` — `core/server/gen/libcore.proto` относительно `pc/`; в раскладке `SOURCE_CODE/pc/core/...` не существует (ядро — сосед) | CONFIRMED |
| V-D05 | a8320772 BUG-D05 | L | `mobile/app/build.gradle.kts:16-17` — `versionCode=1`, `versionName="1.0"` при APK линии 1.0.5 в `MOBILE_RELEASE/`; `signingConfig` у release нет | CONFIRMED |
| V-D06 | a8320772 BUG-D06, 6ed9e1af X-3 | M | `PC_CLEAN_BUILD/PHANTOM.exe`, `geoip.dat`, `MOBILE_RELEASE/*.apk` — 133-байтные LFS-указатели (проверено `stat` + `head`), `.gitattributes:1-4`, а слово `lfs` **не встречается** ни в `README.md`, ни в `DOCUMENTATION/` | CONFIRMED |
| V-D07 | a8320772 BUG-D06 | L | `SOURCE_CODE/mobile/AGENTS.md` — абсолютные пути `C:\WORKS\…`; `.claude/tools/ApiCheck.java` отсутствует, при этом `KNOWLEDGE_AND_MEMORY/BUGFIX_CASE_STUDIES.md:58` на него ссылается | CONFIRMED |
| V-D08 | 6ed9e1af X-5 | L (info) | `AUDIT_REPORTS/summary.md` п.2 («утечка `openReaders`») и п.3 («`std::thread`») противоречат `AUDIT_REPORTS/concurrency.md` §2 (`Refuted`) и коду: `std::thread` в `pc/src|include` не встречается, `StatementPtr` создаётся до `bindArgs` (`Database.h:181-193`); номера строк в `concurrency.md` §3 (`546,593`) не соответствуют реальным (`706,753`) | CONFIRMED |

---

## Сводка

| Показатель | Значение |
|---|---|
| Уникальных записей после дедупликации | **65** (V-P15 — дубль V-P04, не считается) |
| Из них дефектов | **64** (V-M12 — документированное ограничение, не дефект) |
| H — неверная маршрутизация / краш / потеря конфигурации / несобираемость | **10**: V-X01, V-X02, V-M01, V-M02, V-M03, V-M04, V-P04, V-P05 (H/M), V-D01, V-D02 |
| M | **22** |
| L | **33** |

По областям: interop-ссылки — 9, LAN — 11, ПК (БД/UI/подписки/обновления) — 14, телефон — 12, бандл — 5, ядро Go — 6, сборка/дистрибуция/документация — 8. Записи с двойной оценкой (V-L01, V-L04, V-L05, V-P05, V-M04) отнесены к более высокой из двух.

Расхождения тяжести с ветками (все — в сторону понижения, кроме явно указанных): PC-1/`C-2` High → **M**; CORE-1/`C-4` High → **L**; BUG-S04 Medium → **REFUTED**; BUG-P02/`U-2` Low/High → **L/M**; REV-05/S03 Medium → **M/H** (краш приложения по внешнему входу).
