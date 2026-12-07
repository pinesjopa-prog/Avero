# Сборка Avero из исходников (Windows x64)

Руководство по сборке собственного форка **Chromium 159** для Avero с поддержкой видеокодеков (**H.264**, **AAC**, **Widevine DRM**), нативным WebUI и установщиком Inno Setup.

**Требования к системе:**
- Windows 10 / 11 x64, от 16 ГБ ОЗУ (рекомендуется 32 ГБ; на 16 ГБ используйте `-Jobs 5`).
- Рабочий SSD-диск (путь без кириллицы, например `D:\avero-build`) — **~150 ГБ** свободно на время первой сборки (после сжатия `-Compact` занимает 60–90 ГБ).
- На диске `C:` — около **10 ГБ** (для компонентов Visual Studio и Windows SDK).

---

## 1. Visual Studio 2022 и Windows SDK

1. Установите **Visual Studio 2022 Community** или **Build Tools** с рабочей нагрузкой **«Разработка классических приложений на C++»**.
2. В разделе **«Отдельные компоненты»** отметьте:
   - **Windows 11 SDK (`10.0.28000` или выше)** — если нужной версии нет в VS Installer, установите через PowerShell от администратора:
     ```powershell
     winget install --id Microsoft.WindowsSDK.10.0.28000
     ```
   - **ATL C++** и **MFC C++** для последней версии средств сборки v143 (x86 и x64).
3. В **Параметры → Приложения → Windows Software Development Kit → Изменить** отметьте **Debugging Tools for Windows**.
4. Установите **Inno Setup 6** (нужен для сборки `Avero-Setup-X.Y.Z.exe`).

## 2. Исключение в антивирусе

Добавьте рабочую папку `D:\avero-build` в исключения Защитника Windows / антивируса — иначе проверка сотен тысяч файлов замедлит сборку в 2–3 раза.

## 3. Клонирование репозитория и первичная сборка Chromium

Откройте обычный PowerShell (не от администратора):

```powershell
git clone https://github.com/pinesjopa-prog/Avero.git D:\avero-build\Avero
powershell -ExecutionPolicy Bypass -File "D:\avero-build\Avero\tools\windows\build-chromium.ps1" -Root D:\avero-build -Compact -Jobs 5
```

- `-Compact` сжимает исходники средствами Windows (экономит 30–40% диска).
- `-Jobs 5` ограничивает параллелизм компиляции (оптимально для 16 ГБ ОЗУ).
- Если сборка прервалась, повторный запуск продолжит с места остановки.

## 4. Сборка и упаковка Avero

После того как базовый Chromium собран, все дальнейшие пересборки Avero выполняются инкрементально (обычно 2–4 минуты при изменении C++, или ~15 секунд с флагом `-SkipBuild` при изменении только HTML/CSS/JS):

```powershell
$env:PYTHONUTF8 = "0"
$env:DEPOT_TOOLS_UPDATE = "0"
powershell -ExecutionPolicy Bypass -File "D:\avero-build\Avero\tools\windows\package-avero-fork.ps1" -Root D:\avero-build -Jobs 5
```

Готовый портативный браузер собирается в `D:\avero-build\avero-browser\Avero.exe` (~547 МБ).

## 5. Сборка установщика (Inno Setup 6)

```powershell
& "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe" "/DAppVersion=0.8.2" "/DPackageDir=D:\avero-build\avero-browser" "/OD:\avero-build\Avero\dist" "D:\avero-build\Avero\installer\avero.iss"
```

Готовый установщик сохраняется в `D:\avero-build\Avero\dist\Avero-Setup-0.8.2.exe`.

---

## Полезные советы

- **Проверка кодеков:** откройте видео на H.264/AAC (YouTube, Кинопоиск, Okko). Модуль **Widevine** при необходимости обновляется в `chrome://components`.
- **Нехватка памяти при сборке:** уменьшите `-Jobs 4` и убедитесь, что файл подкачки Windows размещён на диске с достаточным свободным местом.
- **Очистка промежуточных файлов (`out`):** запустите `build-chromium.ps1 -Root D:\avero-build -Clean` (освободит 20–40 ГБ, но следующая сборка C++ снова будет полной).
