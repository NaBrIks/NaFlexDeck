# NaSDeck

Сенсорный пульт на ESP32-S3, NaCBORUIforLVGL и NaWServer. .NET-агент загружает экран по WebSocket, принимает нажатия и обновляет состояние панели. Кнопка может запускать программу, указанную в локальном профиле агента. Демопрофиль выводит названия нажатых кнопок.

## Сборка ESP32-S3

Текущая плата — Waveshare ESP32-S3-Touch-LCD-7, RGB 800×480, GT911, 16 МиБ flash и 8 МиБ Octal PSRAM. Макет рассчитан также на 480×320, как в Windows-стенде. Физический дисплей 480×320 потребует своего драйвера и распиновки.

Сборка использует общий пакет PlatformIO `framework-espidf-6.1` (ESP-IDF 6.1.0), CMake 3.30.2, Ninja 1.12.1 и Espressif GCC 15.2.0+20251204. Пакеты CMake и Ninja берутся из общего каталога под именами `tool-cmake-3.30.2` и `tool-ninja-1.12.1`. Библиотеки и компоненты ESP-IDF зафиксированы в `src/idf_component.yml` и `dependencies.lock`.

```powershell
pio run -e s3-lcd7-idf61
```

После загрузки всех шести компонентов из lock-файла сборку можно повторить без сети:

```powershell
$env:IDF_COMPONENT_MANAGER = '0'
pio run -e s3-lcd7-idf61
Remove-Item Env:IDF_COMPONENT_MANAGER
```

Для Wi-Fi скопируйте `src/wifi_secret.example.hpp` в игнорируемый `src/wifi_secret.hpp` и задайте SSID, пароль и уникальный токен. Без настроек отображается автономный экран. Панель сообщает адрес вида `ws://192.0.2.20:8765/ws`. Используйте только доверенную локальную сеть. Токен передаётся в заголовке Bearer по незашифрованному соединению. Перед прошивкой общей платы сверяются чип, MAC и установленная таблица разделов.

## Запуск на Windows

Сначала загрузите компоненты командой сборки ESP32-S3 выше. Стенд и генератор CBOR используют те же закреплённые компоненты. Для стенда нужны инструменты C++ Visual Studio с Windows SDK, CMake и Ninja. Для агента нужен .NET 10. Выполняйте команды из корня NaSDeck в Developer PowerShell for Visual Studio.

```powershell
npm ci --prefix managed_components/nacboruiforlvgl --ignore-scripts
node tools/encode-screen.mjs
New-Item -ItemType Directory -Force local | Out-Null
node tools/encode-screen.mjs src/ui/project.json local/demo.cbor profiles/demo.json
cmake -S native -B local/native -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build local/native
.\local\native\nasdeck_panel.exe src/ui/project.cbor
```

В другом терминале запустите агент. Если стенду задан `NASDECK_TOKEN`, передайте агенту тот же токен. Для устройства вместо loopback используйте его адрес.

```powershell
dotnet run --project agent -c Release -- ws://127.0.0.1:8765/ws local/demo.cbor profiles/demo.json
```

Нажмите любую кнопку. Агент напечатает её название, а панель покажет ответ в фиксированной строке состояния. Чтобы назначить запуск приложения, в своей копии профиля добавьте к кнопке `executable` и при необходимости массив `arguments`. После изменений сгенерируйте CBOR из того же профиля и перезапустите агент. Для новой компоновки редактируйте `src/ui/project.json`. Обновление проекта по сети применяется в памяти.

## Раскладка OBS

В OBS Studio откройте Tools → WebSocket Server Settings и включите сервер. Профиль рассчитан на obs-websocket 5.x, встроенный в OBS Studio 28 и новее. Задайте пароль в переменной окружения `NASDECK_OBS_PASSWORD` в терминале агента.

```powershell
New-Item -ItemType Directory -Force local | Out-Null
Copy-Item profiles/obs.json local/obs-profile.json
node tools/encode-screen.mjs src/ui/obs.json local/obs.cbor local/obs-profile.json
dotnet run --project agent -c Release -- ws://127.0.0.1:8765/ws local/obs.cbor local/obs-profile.json
```

Перед запуском укажите в `local/obs-profile.json` точные имена сцен в полях `scene`. Для глобальных источников Mic/Aux и Desktop Audio можно оставить `microphone` и `desktopAudio` пустыми. Для источника, добавленного вручную в сцену, задайте его имя из микшера OBS. Если меняете видимые названия кнопок `label`, пересоберите CBOR той же командой.

Ползунок задаёт линейное усиление входа микрофона в OBS. 100% соответствует коэффициенту 1.0 (0 dB). Изменения передаются по мере движения. При подключении и по кнопке Sync уровень считывается из OBS. Если OBS вернёт ошибку записи уровня, Sync повторно считывает значение и включает регулятор при успешном ответе. Перемещение фейдера в OBS обновляет значение панели по нажатию Sync.

Иконки взяты из Tabler Icons по закреплённой ревизии. Исходные SVG, лицензия MIT и ревизия лежат в `src/ui/tabler`. Для пересборки встраиваемых иконок выполните `python tools/build-icons.py` с установленными CairoSVG и Pillow.

Следующие этапы — состояния отдельных клавиш, переключение страниц, интеграции системных API и USB CDC/HID. В ESP32-S3 USB-OTG и USB-Serial-JTAG используют общий внутренний PHY. [Документация Espressif](https://docs.espressif.com/projects/esp-usb/en/latest/esp32s3/usb_device.html)

[Архитектура и протокол](docs/architecture.md) · [Лицензия](LICENSE) · [Происхождение адаптера LCD7](docs/architecture.md#lcd7)
