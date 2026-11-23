# Avero

Минималистичный приватный браузер для Windows на основе Chromium
([CEF — Chromium Embedded Framework](https://github.com/chromiumembedded/cef), Chrome-режим).

> Статус: ранний прототип. Одна вкладка работает; переключение между
> несколькими вкладками пока нестабильно (см. «Известные проблемы»).

## Устройство
- `src/` — код браузера на C++:
  - `app.*` — запуск, настройки Chromium, схема `avero://`;
  - `browser_window.*` — окно без рамки, вкладки, горячие клавиши;
  - `tab_client.*` — события браузеров (заголовки, иконки, команды Chrome);
  - `ui_scheme.*` — страницы интерфейса `avero://ui/...` и команды от полосы вкладок;
  - `privacy.*` — отключение фоновых обращений Chromium к Google;
  - `main_win.cc` / `main_linux.cc` — точки входа.
- `ui/` — интерфейс на HTML/CSS/JS: полоса вкладок (`strip.*`), новая вкладка.
- `cmake/DownloadCEF.cmake` — CMake сам скачивает нужную версию CEF.

Окно: сверху своя полоса вкладок (HTML), под ней родная панель Chrome
(адресная строка, кнопки расширений), ниже страница.

## Сборка установочного архива
Каждый push в `main` собирает Avero на GitHub Actions:
вкладка **Actions** → последний запуск → **Artifacts** → `Avero-Windows-x64`
(zip-архив; распаковать и запустить `Avero.exe`).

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

## Известные проблемы
- В CEF в одном окне может быть только один Chrome-браузер. Avero подменяет
  его при переключении вкладок, и Chromium это переносит плохо: новые вкладки
  могут открываться пустыми, пропадает панель Chrome, наведение на ссылку
  перед переключением роняет браузер. Нужна другая схема вкладок.
- Иконка у `Avero.exe` пока стандартная от CEF (иконка окна — своя).
