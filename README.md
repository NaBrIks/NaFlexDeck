# NaSDeck

Сенсорный пульт на ESP32-S3, NaCBORUIforLVGL и NaWServer. Самостоятельно управляет записью, сценами и звуком OBS по WebSocket. Для действий на ПК .NET-агент загружает экран, принимает нажатия и обновляет состояние панели. Кнопка может запускать программу, указанную в локальном профиле агента. Демопрофиль выводит названия нажатых кнопок.

## Сборка ESP32-S3

Текущая плата — Waveshare ESP32-S3-Touch-LCD-7, RGB 800×480, GT911, 16 МиБ flash и 8 МиБ Octal PSRAM. Windows-стенд использует ту же геометрию 800×480. Другой физический дисплей потребует своего драйвера и распиновки.

Сборка использует ESP-IDF 6.1.0, CMake 3.30.2, Ninja 1.12.1 и Espressif GCC 15.2.0+20251204. Общий каталог пакетов PlatformIO должен содержать `framework-espidf-v6.1` и `tool-ninja-1.12.1`. CMake и компиляторы PlatformIO подбирает по версиям из `platformio.ini`. ESP-IDF Component Manager загружает зафиксированные зависимости из `src/idf_component.yml` и `dependencies.lock`, включая NaWFstore.

Команды выполняются из корня NaSDeck. PlatformIO сохраняет сборку в `../local/builds/NaSDeck/firmware`, а рабочий sdkconfig — в `../local/NaSDeck/sdkconfig.s3-lcd7-idf61`. Постоянные локальные настройки находятся в `../local/NaSDeck`, пересобираемые файлы и результаты проверок — в `../local/builds/NaSDeck`. Встроенный `src/ui/project.cbor` остаётся версионируемым ресурсом интерфейса.

```powershell
pio run -e s3-lcd7-idf61
```

После загрузки всех семи компонентов в `managed_components` сборку можно повторить без сети.

```powershell
$env:IDF_COMPONENT_MANAGER = '0'
pio run -e s3-lcd7-idf61
Remove-Item Env:IDF_COMPONENT_MANAGER
```

Для входящего WebSocket задайте уникальный `NASDECK_TOKEN` в `../local/NaSDeck/include/NaSDeckPrivate/wifi_secret.hpp`; при первичной настройке скопируйте туда `src/wifi_secret.example.hpp`. Этот каталог находится вне репозитория. Без токена сервер агента не запускается; прямое подключение к OBS может работать самостоятельно. NaWFstore использует сохранённые в NVS сети из `nawfstore/cfg0,cfg1` (формат NWF1), их приоритеты и штатное переподключение. NaSDeck задаёт свой режим работы Wi‑Fi без таймера. При первом запуске на плате без записей NaWFstore можно задать в том же заголовке начальный SSID и пароль. Лимит добавления составляет пять профилей. Ранее сохранённые списки до восьми профилей читаются полностью.

После получения IPv4 панель запускает WebSocket и сообщает адрес вида `ws://192.0.2.20:8765/ws`. Используйте доверенную локальную сеть, поскольку токен передаётся в заголовке Bearer по незашифрованному соединению.

Разметка общей LCD7 в `partitions.csv` включает два OTA-слота, NVS `0x9000 / 0x6000` (24 КиБ) и SPIFFS `project` `0xC00000 / 0x400000`. На общей плате сначала сверяйте чип, MAC, установленную таблицу и текущий OTA-слот. Записывайте только образ приложения в согласованный слот и переключайте загрузку отдельно. Обычный `pio run -t upload` пишет служебные области, поэтому он предназначен для отдельной платы.

## Запуск на Windows

Сначала загрузите компоненты командой сборки ESP32-S3 выше. Стенд и генератор CBOR используют те же закреплённые компоненты. Для стенда нужны инструменты C++ Visual Studio с Windows SDK, CMake и Ninja. Для агента и редактора нужен .NET 11. Выполняйте команды из корня NaSDeck в Developer PowerShell for Visual Studio.

```powershell
npm ci --prefix managed_components/nacboruiforlvgl --ignore-scripts
node tools/encode-screen.mjs
New-Item -ItemType Directory -Force ../local/builds/NaSDeck/ui | Out-Null
node tools/encode-screen.mjs src/ui/demo.json ../local/builds/NaSDeck/ui/demo.cbor profiles/demo.json
cmake -S native -B ../local/builds/NaSDeck/native -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build ../local/builds/NaSDeck/native
..\local\builds\NaSDeck\native\nasdeck_panel.exe ../local/builds/NaSDeck/ui/demo.cbor
```

В другом терминале запустите агент. Если стенду задан `NASDECK_TOKEN`, передайте агенту тот же токен. Для устройства вместо loopback используйте его адрес.

```powershell
dotnet run --project agent -c Release --artifacts-path ../local/builds/NaSDeck/dotnet -- ws://127.0.0.1:8765/ws ../local/builds/NaSDeck/ui/demo.cbor profiles/demo.json
```

Нажмите любую кнопку. Агент напечатает её название, а панель покажет ответ в фиксированной строке состояния. Чтобы назначить запуск приложения, сохраните свою копию профиля в `../local/NaSDeck/profiles` и добавьте к кнопке `executable` и при необходимости массив `arguments`. После изменений сгенерируйте CBOR из того же профиля и перезапустите агент. Для новой компоновки редактируйте `src/ui/project.json`. Обновление проекта по сети применяется в памяти. Для сборки редактора используйте `dotnet build editor -c Release --artifacts-path ../local/builds/NaSDeck/dotnet`.

## Управление OBS с панели

Встроенный проект содержит четыре страницы с постоянными нижними вкладками: «Пульт», «Звук», «Инфо» и «Шрифты». Начальный «Пульт» объединяет запись, сцены и аудиовходы. Подключение к OBS выполняется напрямую через NaWServer WSClient. Для устройства скопируйте `src/obs_secret.example.hpp` в `../local/NaSDeck/include/NaSDeckPrivate/obs_secret.hpp` и задайте числовой LAN IPv4, порт и при необходимости пароль OBS. Wi-Fi использует общие профили NaWFstore. Токен входящего подключения агента задаётся отдельно.

Для Windows-стенда задайте `NASDECK_OBS_ADDRESS`, при необходимости `NASDECK_OBS_PORT` (4455 по умолчанию) и `NASDECK_OBS_PASSWORD` в окружении процесса. Запустите `nasdeck_panel.exe src/ui/project.cbor`. Тестовая плата и Windows используют один OBS-контроллер и те же CBOR-экраны. Сборка Windows также связывает `crypt32` для аутентификации OBS.

Студийное табло «Пульта» показывает ON AIR при подтверждённом эфире, REC при записи и приглушённые READY/PAUSED/OFF либо переходный WAIT. При потере связи табло становится OFF, команды прошлого соединения удаляются. Соседний таймер с постоянной подписью REC показывает длительность записи, включая случай ON AIR. Четыре отдельные player-кнопки выполняют Record/Pause/Resume/Stop; у табло действий нет. Stop требует второго нажатия в течение четырёх секунд. Интервал задаётся `NASDECK_OBS_STOP_CONFIRMATION_MS`, 0 отключает подтверждение. Путь готового файла находится в «Инфо».

Клавиши объединены в кассетную капсулу 272×56 px со скруглёнными концами и разделителями: Record шириной 80 px, остальные — по 64 px. Record целиком красная, символ ярче, disabled-состояние приглушено. Первое нажатие Stop подсвечивает саму клавишу оранжевым без внешней рамки, сохраняя закруглённый край. Панель и её палитра заданы стандартными JSON-стилями; поведение команд и подтверждения Stop сохранено.

На «Пульте» все сцены 1–9 доступны напрямую в адаптивной сетке с крупными номерами и названиями, без страниц и банков. Program/Preview различаются цветом. В Studio Mode выбор готовит Preview, кнопка перехода с именем подготовленной сцены переводит её в Program; в обычном режиме выбор меняет Program. Более девяти сцен — отдельный вопрос компоновки.

«Пульт» показывает до шести входов с признаками аудио: заявленный аудиоисточник, включённый захват звука или реально полученные каналы. «Звук» сохраняет весь выбранный inventory, включая серые камеры без подтверждения аудио и с доступными регуляторами для подготовки. На текущем стенде это три входа на «Пульте» и пять на «Звуке». Тишина, Mute и присутствие видео в Program не определяют этот отбор. L/R meters используют dBFS, gain — dB; подписка на InputVolumeMeters действует на обеих страницах. Цифровая шкала «Пульта» находится у правого края, «Звука» — по центру. Контроллер читает до 64 сцен и 16 аудиовходов; полный список имён, путь и диагностика находятся в «Инфо».

Подробности конфигурации, устройства потоков и проверки находятся в [docs/obs.md](docs/obs.md). Отдельный проект для управления OBS через .NET-агент находится в `src/ui/obs-agent.json`.

Основной движок gain следует за пальцем, теневой показывает подтверждение OBS. Независимый `audio:meter` рисует цветовые зоны, плавное падение, удержание пиков и clipping; его ориентация и шкала настраиваются отдельно от фейдера и Mute. На «Звуке» доступны семь настроек отображения. Счётчики RX/TX и UI, ошибки и Refresh находятся в «Инфо». [Поведение и границы общего аудиокомпонента](docs/audio-controls.md).

Проверки сборки v10 от 23.11.2026: Windows native UI — 330 PASS, 0 FAIL; core/loopback — 66 PASS, 0 FAIL; сборка ESP-IDF 6.1 успешна. На LCD7 проверены четыре вкладки, три аудиовхода «Пульта» и пять «Звука», размеры клавиш и шкал, диапазон 0/+6/0 и bitmap ×1/×2/×3/×1. На свободном OBS кнопками платы выполнены Start/Pause/Resume/двойной Stop, выбор сцены, Mute и движение фейдера со схождением основного и теневого движков; исходные настройки восстановлены. Диагностический WebSocket оборвался после второго Stop, но новое подключение подтвердило завершённую платой запись и полученный путь файла; причина разрыва не установлена. Таблица разделов, NVS и project сохранены, приложение сверено чтением Flash. Подробные метрики и границы проверки находятся в [docs/obs.md](docs/obs.md#проверено-для-модели-v10-23112026).

## Раскладка OBS через .NET-агент

В OBS Studio откройте Tools → WebSocket Server Settings и включите сервер. Профиль использует obs-websocket 5.7.6 / RPC 1. Задайте пароль в переменной окружения `NASDECK_OBS_PASSWORD` в терминале агента.

```powershell
New-Item -ItemType Directory -Force ../local/NaSDeck/profiles | Out-Null
New-Item -ItemType Directory -Force ../local/builds/NaSDeck/ui | Out-Null
Copy-Item profiles/obs.json ../local/NaSDeck/profiles/obs.json
node tools/encode-screen.mjs src/ui/obs-agent.json ../local/builds/NaSDeck/ui/obs.cbor ../local/NaSDeck/profiles/obs.json
dotnet run --project agent -c Release --artifacts-path ../local/builds/NaSDeck/dotnet -- ws://127.0.0.1:8765/ws ../local/builds/NaSDeck/ui/obs.cbor ../local/NaSDeck/profiles/obs.json
```

Копирование профиля выполняется при первичной настройке. Перед генерацией CBOR укажите в `../local/NaSDeck/profiles/obs.json` точные имена сцен в полях `scene`. Для глобальных источников Mic/Aux и Desktop Audio можно оставить `microphone` и `desktopAudio` пустыми. Для источника, добавленного вручную в сцену, задайте его имя из микшера OBS. Если меняете видимые названия кнопок `label`, пересоберите CBOR той же командой.

Ползунок задаёт линейное усиление входа микрофона в OBS. 100% соответствует коэффициенту 1.0 (0 dB). Изменения передаются по мере движения. При подключении и по кнопке Sync уровень считывается из OBS. Если OBS вернёт ошибку записи уровня, Sync повторно считывает значение и включает регулятор при успешном ответе. Перемещение фейдера в OBS обновляет значение панели по нажатию Sync.

Иконки взяты из Tabler Icons по закреплённой ревизии. Исходные SVG, лицензия MIT и ревизия лежат в `src/ui/tabler`. Для пересборки встраиваемых иконок выполните `python tools/build-icons.py` с установленными CairoSVG и Pillow.

Следующие этапы — состояния отдельных клавиш, переключение страниц, интеграции системных API и USB CDC/HID. В ESP32-S3 USB-OTG и USB-Serial-JTAG используют общий внутренний PHY. [Документация Espressif](https://docs.espressif.com/projects/esp-usb/en/latest/esp32s3/usb_device.html)

[Архитектура и протокол](docs/architecture.md) · [Лицензия](LICENSE) · [Происхождение адаптера LCD7](docs/architecture.md#lcd7)
