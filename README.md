# Avero

Минималистичный приватный браузер для Windows на основе Chromium
([CEF — Chromium Embedded Framework](https://github.com/chromiumembedded/cef), Chrome-режим).

Окно, вкладки, адресная строка и расширения — родные Chrome (надёжно, расширения
из Chrome Web Store работают как в Chrome). Avero настраивает их под себя:
тема и цвета, приватность, встроенная страница новой вкладки, поиск DuckDuckGo.

## Приватность
- **Блокировка рекламы и трекеров** — встроенный [uBlock Origin Lite](https://github.com/uBlockOrigin/uBOL-home)
  (EasyList, EasyPrivacy, фильтры uBlock, защита от вредоносных сайтов). Счётчик
  заблокированного — на его значке. При каждой сборке берётся свежая версия.
- **Очистка ссылок** от трекинговых меток (`utm_*`, `fbclid`, `gclid`, `yclid` и др.).
- **Защитные настройки нового профиля:** блокировка сторонних cookies, режим «только HTTPS»,
  без предзагрузки страниц, WebRTC не раскрывает локальный IP, проверка орфографии
  без отправки текста в Google, отключены рекламные API Privacy Sandbox.
  Применяются один раз — дальше их можно менять в настройках.
- **Без фоновых обращений к Google:** обновление компонентов, сверка времени,
  отчёты о сбоях, подсказки на страницах ошибок, оптимизационные подсказки.
- Поиск по умолчанию — DuckDuckGo.

Известные ограничения: ссылка, с которой запускается сам браузер, может открыться
без очистки от меток; защиты от «отпечатка» браузера (fingerprinting) уровня Brave нет.

## Устройство
- `src/` — код на C++:
  - `app.*` — запуск, тема (акцентный цвет), первое окно, встроенное расширение;
  - `client.*` — учёт вкладок, скрытие лишних кнопок Chrome;
  - `privacy.*` — отключение фоновых обращений к Google, защитные настройки профиля;
  - `main_win.cc` / `main_linux.cc` — точки входа (профиль: `%LOCALAPPDATA%\Avero\User Data`).
- `resources/extension/` — встроенное расширение Avero: новая вкладка, очистка ссылок.
- `tools/fetch_ubol.py` — скачивает uBlock Origin Lite в `third_party/ubol`.
- `cmake/DownloadCEF.cmake` — CMake сам скачивает нужную версию CEF.

## Где взять программу
Каждый push в `main` собирает Avero на GitHub Actions:
вкладка **Actions** → последний запуск → **Artifacts** → `Avero-Windows-x64`
(zip; распаковать и запустить `Avero.exe`).

## Сборка вручную
Windows (Visual Studio 2022+, CMake 3.21+, Python 3):
```bash
python tools/fetch_ubol.py third_party/ubol
cmake -S . -B build -A x64
cmake --build build --config Release --target Avero
```
Linux (для разработки):
```bash
python3 tools/fetch_ubol.py third_party/ubol
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
ninja -C build Avero
./build/src/Release/Avero --no-sandbox
```

## Лицензии сторонних компонентов
- CEF / Chromium — BSD-подобные лицензии (`LICENSE.txt`, `CREDITS.html` в дистрибутиве CEF).
- uBlock Origin Lite — GPLv3, поставляется без изменений; исходный код:
  https://github.com/gorhill/uBlock (папка `platform/mv3`).
