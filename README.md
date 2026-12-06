<p align="center">
  <img src="assets/icon.png" width="128" alt="BluePug icon: a pug on a blue circle">
</p>

<h1 align="center">BluePug 🐶</h1>

BluePug a simple Bluetooth app it uses imgui and liquid glass and there's a little problem everything EVERYTHING IN PUGS!!!🐶🐶🐶 The point of this app is to connect Bluetooth devices if your phone hide's it or some weird errors in your build in Bluetooth AND PUGSSSSS🐶🐶🐶🐶🐶🐶

<p align="center">
  <img src="docs/screenshots/devices.jpg" width="100%" alt="BluePug: list of paired and nearby devices">
</p>

**Русский** · [English](#english)

---

## Что умеет BluePug

- **Находит и подключает** клавиатуры, мыши, наушники, колонки, геймпады и всё остальное по Bluetooth. В том числе **безымянные устройства**, которые телефоны и системные настройки прячут: BluePug показывает их с адресом и типом.
- **Сопряжение по коду.** Код для клавиатуры показан крупно, и нажатые клавиши подсвечиваются по мере ввода. PIN-коды и вопрос «совпадает ли код?» тоже выводятся окном BluePug.
- **Мопс-доктор** проверяет адаптер, радио, службу Bluetooth, разрешения и наполовину сопряжённые устройства. Найденное исправляется одной кнопкой: включить, перезапустить адаптер, запустить или перезапустить службу.
- **Понятные ошибки.** Вместо `org.bluez.Error.AuthenticationFailed` или `0x80070490` мопс объясняет, что случилось и что попробовать.
- **Первый запуск.** Мопс говорит вслух «Привет Мопс!», потом нужно выбрать язык (13 языков, есть поиск), и только после этого открывается Bluetooth.
- **Liquid glass**-интерфейс на Dear ImGui, четыре окраса мопса (с чёрным интерфейс становится тёмным), приятные звуки (их можно выключить).
- **Демо-режим** (`--demo`) с выдуманными устройствами: ничего не отправляется в эфир.

<p align="center">
  <img src="docs/screenshots/hello.jpg" width="49%" alt="Первый запуск: Привет Мопс!">
  <img src="docs/screenshots/language.jpg" width="49%" alt="Выбор языка с поиском">
</p>
<p align="center">
  <img src="docs/screenshots/pairing.jpg" width="49%" alt="Код для клавиатуры при сопряжении">
  <img src="docs/screenshots/doctor.jpg" width="49%" alt="Мопс-доктор">
</p>

## Где работает

| Система | Bluetooth |
|---|---|
| **Linux** | BlueZ через D-Bus (нужен запущенный `bluetoothd`) |
| **Windows 10 / 11** | Windows Runtime (WinRT) |
| **macOS** | пока только демо-режим |

## Скачать

Готовые сборки лежат на вкладке **Actions**: последний успешный запуск **Build**, раздел **Artifacts** (скачивание доступно после входа в GitHub).

- **Windows:** `bluepug-windows-x64` → `bluepug.exe`. Ничего устанавливать не нужно. SmartScreen может предупредить о неизвестном издателе: «Подробнее» → «Выполнить в любом случае».
- **Linux:** `bluepug-linux-x86_64` → распаковать и запустить `./bluepug` (Ubuntu 22.04+, Debian 12+, Fedora 36+ или похожие).
- **macOS:** `bluepug-macos-universal` → `BluePug.app`. Первый запуск через правый клик → «Открыть» (приложение не подписано сертификатом Apple).

## Сборка

Нужны CMake 3.16+ и компилятор C++17 (на Windows — Visual Studio, там используется C++20).

**Linux** (Debian / Ubuntu):

```sh
sudo apt install build-essential cmake ninja-build libglfw3-dev libsystemd-dev libgl-dev
cmake -S . -B build -G Ninja
cmake --build build
./build/bluepug
```

Fedora: `sudo dnf install gcc-c++ cmake ninja-build glfw-devel systemd-devel mesa-libGL-devel`.
Если GLFW в системе нет, CMake скачает GLFW 3.4 сам.

**Windows:** Visual Studio 2022 или новее с нагрузкой «Разработка классических приложений на C++» (в неё входят CMake и Windows SDK с C++/WinRT).

```bat
cmake -S . -B build -A x64
cmake --build build --config Release
build\Release\bluepug.exe
```

**macOS:** Xcode Command Line Tools и CMake (`brew install cmake`).

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
open build/BluePug.app
```

## Параметры запуска

| Параметр | Что делает |
|---|---|
| `--demo` | выдуманные устройства, ничего не отправляется в эфир |
| `--reset` | снова показать первый запуск («Привет Мопс!» и выбор языка) |
| `--mute` | без звуков и без голоса |
| `--lang CODE` | язык, например `ru`, `en`, `uk` |
| `--theme N` | окрас мопса: 0 палевый, 1 чёрный, 2 абрикосовый, 3 серебристый |
| `--screen NAME` | открыть экран `hello`, `language`, `devices`, `doctor` или `settings` |
| `--config DIR` | папка с `settings.ini` |
| `--size WxH`, `--scale S` | размер окна и масштаб интерфейса |
| `--screenshot FILE`, `--shot-delay SEC` | сохранить PNG через SEC секунд и выйти |
| `--script STEPS` | шаги по времени, например `"1 scan; 4 pair Keys; 9 shot a.png; 9.5 quit"` |

Настройки хранятся в `~/.config/bluepug` (Linux), `%APPDATA%\BluePug` (Windows) и `~/Library/Application Support/BluePug` (macOS).

## Языки

Русский, English, Українська, 简体中文, Français, Deutsch, Español, Português, Italiano, Polski, Türkçe, 日本語, 한국어.

Поиск понимает родное название, английское и код: «рус», «russian» и «ru» найдут русский.
Файлы переводов лежат в `assets/lang/*.lang` и встроены в программу. Свой язык добавляется без пересборки:

1. скопируйте `assets/lang/en.lang` и поменяйте заголовок (`@code`, `@name`, `@english`, `@greeting`, `@aliases`);
2. переведите строки и проверьте файл: `python3 tools/check_lang.py`;
3. положите его в папку `lang` рядом с программой или в папку настроек (`.../BluePug/lang`).

«Привет Мопс!» произносится системным голосом: `spd-say` или `espeak-ng` на Linux, встроенные голоса Windows, `say` на macOS.

## Звуки и иконка

Звуки сделаны в [earshot](https://github.com/Leonxlnx/earshot) и найдены через [Openverse](https://openverse.org) (CC0). Источники и лицензии перечислены в [`assets/sounds/CREDITS.md`](assets/sounds/CREDITS.md).

Иконку рисует само приложение: `bluepug --export-icons DIR` сохраняет её в разных размерах, а `python3 tools/make_icons.py DIR` собирает `assets/windows/bluepug.ico` и `assets/macos/bluepug.icns`.

## Устройство проекта

```
src/           приложение: экраны (App*.cpp), liquid glass (gfx/Glass.cpp), мопсы и виджеты (ui/)
src/bt/        Bluetooth: BlueZBackend (Linux), WinRTBackend (Windows), DemoBackend
assets/        шрифты, языки, звуки, иконки
tools/         check_lang.py, make_icons.py, make_sounds.py, embed.cmake
third_party/   Dear ImGui, glad, stb, miniaudio
```

---

<a id="english"></a>

## English

### What BluePug does

- **Finds and connects** keyboards, mice, headphones, speakers, gamepads and everything else over Bluetooth, including **nameless devices** that phones and system settings hide: BluePug lists them with their address and type.
- **Pairing with codes.** The code for a keyboard is shown in big keys that light up as you type. PINs and "does this code match?" questions show up as BluePug dialogs too.
- **Pug Doctor** checks the adapter, the radio, the Bluetooth service, permissions and half-paired devices. Problems are fixed with one button: turn on, restart the adapter, start or restart the service.
- **Readable errors.** Instead of `org.bluez.Error.AuthenticationFailed` or `0x80070490`, the pug explains what happened and what to try.
- **First run.** The pug says "Привет Мопс!" out loud, then you pick a language (13 languages, with search), and only then comes Bluetooth.
- **Liquid glass** interface built with Dear ImGui, four pug coats (the black one makes the interface dark), and pleasant sounds (they can be turned off).
- **Demo mode** (`--demo`) with made-up devices: nothing is sent over the air.

### Platforms

| System | Bluetooth |
|---|---|
| **Linux** | BlueZ over D-Bus (needs a running `bluetoothd`) |
| **Windows 10 / 11** | Windows Runtime (WinRT) |
| **macOS** | demo mode only, for now |

### Download

Builds are on the **Actions** tab: open the latest successful **Build** run and go to **Artifacts** (you need to be signed in to GitHub to download them).

- **Windows:** `bluepug-windows-x64` → `bluepug.exe`. Nothing to install. If SmartScreen warns about an unknown publisher, choose "More info" → "Run anyway".
- **Linux:** `bluepug-linux-x86_64` → unpack and run `./bluepug` (Ubuntu 22.04+, Debian 12+, Fedora 36+ or similar).
- **macOS:** `bluepug-macos-universal` → `BluePug.app`. Open it the first time with right-click → "Open" (it isn't signed with an Apple certificate).

### Building

You need CMake 3.16+ and a C++17 compiler (Visual Studio on Windows, where the code is built as C++20).

```sh
# Linux (Debian / Ubuntu)
sudo apt install build-essential cmake ninja-build libglfw3-dev libsystemd-dev libgl-dev
cmake -S . -B build -G Ninja && cmake --build build && ./build/bluepug
```

```bat
:: Windows: Visual Studio 2022 or newer with "Desktop development with C++"
cmake -S . -B build -A x64
cmake --build build --config Release
build\Release\bluepug.exe
```

```sh
# macOS: Xcode Command Line Tools + CMake
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build --parallel && open build/BluePug.app
```

If GLFW isn't installed, CMake downloads GLFW 3.4 by itself. Run `bluepug --help` for the command line options (the table above lists them).

### Languages

Russian, English, Ukrainian, Chinese (Simplified), French, German, Spanish, Portuguese, Italian, Polish, Turkish, Japanese and Korean. The search understands native names, English names and codes.

To add a language without rebuilding, copy `assets/lang/en.lang`, change its header (`@code`, `@name`, `@english`, `@greeting`, `@aliases`), translate it, check it with `python3 tools/check_lang.py`, and put it in a `lang` folder next to the program or in the settings folder (`.../BluePug/lang`).

### Credits

- [Dear ImGui](https://github.com/ocornut/imgui) (MIT), [GLFW](https://www.glfw.org) (zlib), [glad](https://github.com/Dav1dde/glad), [stb](https://github.com/nothings/stb) and [miniaudio](https://miniaud.io) (public domain / MIT).
- [Nunito](https://github.com/googlefonts/nunito) font (SIL OFL 1.1) and [Lucide](https://lucide.dev) icons (ISC).
- Sounds: [earshot](https://github.com/Leonxlnx/earshot) and CC0 recordings found with [Openverse](https://openverse.org); see [`assets/sounds/CREDITS.md`](assets/sounds/CREDITS.md).

BluePug itself is under the [MIT License](LICENSE). 🐶
