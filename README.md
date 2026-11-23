# Avero

Минималистичный приватный браузер для Windows на основе Chromium
([CEF — Chromium Embedded Framework](https://github.com/chromiumembedded/cef), Chrome-режим).

Окно, вкладки, адресная строка и расширения — родные Chrome (надёжно, расширения
из Chrome Web Store работают как в Chrome). Avero настраивает их под себя:
тема и цвета, приватность, встроенная страница новой вкладки, поиск DuckDuckGo.

## Устройство
- `src/` — код на C++:
  - `app.*` — запуск, тема (акцентный цвет), первое окно, встроенное расширение;
  - `client.*` — учёт вкладок, скрытие лишних кнопок Chrome;
  - `privacy.*` — отключение фоновых обращений Chromium к Google;
  - `main_win.cc` / `main_linux.cc` — точки входа (профиль: `%LOCALAPPDATA%\Avero\User Data`).
- `resources/extension/` — встроенное расширение Avero: новая вкладка и поиск по умолчанию.
- `cmake/DownloadCEF.cmake` — CMake сам скачивает нужную версию CEF.

## Где взять программу
Каждый push в `main` собирает Avero на GitHub Actions:
вкладка **Actions** → последний запуск → **Artifacts** → `Avero-Windows-x64`
(zip; распаковать и запустить `Avero.exe`).

## Сборка вручную
Windows (Visual Studio 2022+, CMake 3.21+):
```bash
cmake -S . -B build -A x64
cmake --build build --config Release --target Avero
```
Linux (для разработки):
```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
ninja -C build Avero
./build/src/Release/Avero --no-sandbox
```
