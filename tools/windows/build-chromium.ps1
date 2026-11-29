<#
  Avero — сборка Chromium с поддержкой видео (H.264, AAC, Widevine) на Windows.

  Шаг 1 перехода Avero на свой движок: проверяем, что компьютер справляется,
  и узнаём реальное время сборки. Правок Avero здесь пока нет.

  Запуск (обычный PowerShell, НЕ от администратора):
    powershell -ExecutionPolicy Bypass -File build-chromium.ps1 -Root D:\avero-build

  Параметры:
    -Root      рабочая папка на диске со свободными ~150 ГБ (не на C:).
               Короткий путь лучше: у Chromium очень длинные пути к файлам.
    -Version   версия Chromium (например 158.0.8127.18). По умолчанию —
               текущая стабильная версия для Windows.
    -Jobs      сколько файлов собирать одновременно. 8 — для 16 ГБ памяти;
               если сборка падает с нехваткой памяти, запустите с -Jobs 6.
    -SkipSync  не скачивать исходники заново (только пересобрать).
    -Compact   сжать исходники средствами Windows (NTFS): минус ~30–40% места.
               Один раз, около часа; сборка от этого почти не замедляется.
    -Clean     ничего не собирать, только освободить место: удалить
               промежуточные файлы сборки (~20–40 ГБ). Готовый браузер
               (<Root>\browser) и исходники остаются; следующая сборка
               будет полной (часы, а не минуты).

  Экономия места (делается всегда):
    • скачивается только нужная версия, без истории изменений;
    • без отладочных символов (они заняли бы ещё десятки ГБ);
    • готовый браузер копируется в <Root>\browser (~0,5 ГБ) — его можно
      запускать и после -Clean;
    • временные файлы удаляются после сборки.

  Скрипт можно запускать повторно: уже скачанное и собранное он продолжит,
  а не начнёт сначала. Журнал и итоги — в папке <Root>\logs.

  Что скрипт меняет вне рабочей папки: глобальные настройки git, которые
  рекомендует Chromium (core.longpaths и др.). Больше ничего.
#>
param(
  [string]$Root = "D:\avero-build",
  [string]$Version = "",
  [int]$Jobs = 8,
  [switch]$SkipSync,
  [switch]$Compact,
  [switch]$Clean
)

$ErrorActionPreference = "Stop"
$ProgressPreference = "SilentlyContinue"   # Invoke-WebRequest без полосы — в разы быстрее
$Root = [System.IO.Path]::GetFullPath($Root)
$started = Get-Date

# ---------------------------------------------------------------- журнал
New-Item -ItemType Directory -Force -Path "$Root\logs", "$Root\tmp", "$Root\cache" | Out-Null
$stamp = Get-Date -Format "yyyy-MM-dd_HH-mm"
$logPath = "$Root\logs\build-$stamp.log"
$summaryPath = "$Root\logs\summary.txt"
$log = New-Object System.IO.StreamWriter($logPath, $true, (New-Object System.Text.UTF8Encoding($false)))
$log.AutoFlush = $true
$summary = New-Object System.Collections.Generic.List[string]

function Say([string]$text) {
  Write-Host $text -ForegroundColor Cyan
  $log.WriteLine("### $text")
}

function Note([string]$text) {
  $summary.Add($text)
  Say $text
}

function Save-Summary {
  $summary | Set-Content -Path $summaryPath -Encoding UTF8
}

# Запускает внешнюю программу, выводит и записывает её вывод в журнал.
# При ошибке останавливает скрипт с понятным сообщением.
function Run([string]$name, [scriptblock]$block) {
  Say "==> $name"
  $t0 = Get-Date
  $old = $ErrorActionPreference
  $ErrorActionPreference = "Continue"    # сообщения в stderr — не ошибка
  & $block 2>&1 | ForEach-Object {
    $line = "$_"
    Write-Host $line
    $log.WriteLine($line)
  }
  $code = $LASTEXITCODE
  $ErrorActionPreference = $old
  $mins = [math]::Round(((Get-Date) - $t0).TotalMinutes, 1)
  if ($code -ne 0) {
    Note "ОШИБКА на шаге «$name» (код $code) через $mins мин."
    Save-Summary
    throw "Шаг «$name» завершился с ошибкой. Пришлите файлы $summaryPath и $logPath"
  }
  Note "Готово: $name — $mins мин."
}

# Сколько места свободно и сколько занимает готовый браузер (быстро:
# не обходим сотни тысяч файлов исходников).
function Report-Space {
  $browserGb = 0
  if (Test-Path "$Root\browser") {
    $browserGb = [math]::Round(((Get-ChildItem "$Root\browser" -Recurse -File |
                                  Measure-Object Length -Sum).Sum) / 1GB, 1)
  }
  Note ("Готовый браузер: {0} ГБ. Свободно на диске {1}: {2} ГБ" -f `
        $browserGb, $drive.Name, [math]::Round((Get-PSDrive $drive.Name).Free / 1GB))
}

# Компьютер не уйдёт в сон, пока работает скрипт (настройки питания не меняются).
Add-Type -Namespace Avero -Name Power -MemberDefinition @'
[System.Runtime.InteropServices.DllImport("kernel32.dll")]
public static extern uint SetThreadExecutionState(uint flags);
'@
[void][Avero.Power]::SetThreadExecutionState([uint32]2147483649)  # ES_CONTINUOUS | ES_SYSTEM_REQUIRED

$failed = $false
try {
  # ------------------------------------------------------------ проверки
  Note "Avero: сборка Chromium. Начало: $started"
  Note "Рабочая папка: $Root"

  $drive = (Get-Item $Root).PSDrive
  $freeGb = [math]::Round($drive.Free / 1GB)
  $ramGb = [math]::Round((Get-CimInstance Win32_ComputerSystem).TotalPhysicalMemory / 1GB)
  $cpu = (Get-CimInstance Win32_Processor | Select-Object -First 1)
  $disk = "неизвестно"
  try {
    $part = Get-Partition -DriveLetter $drive.Name -ErrorAction Stop
    $disk = (Get-PhysicalDisk | Where-Object DeviceId -eq $part.DiskNumber | Select-Object -First 1).MediaType
  } catch {}
  Note "Компьютер: $($cpu.Name), потоков: $($cpu.NumberOfLogicalProcessors), память: $ramGb ГБ"
  Note "Диск $($drive.Name): свободно $freeGb ГБ, тип: $disk"

  # ---- Режим -Clean: только освободить место.
  if ($Clean) {
    Say "==> Удаляю промежуточные файлы сборки и временные файлы"
    foreach ($dir in @("$Root\chromium\src\out", "$Root\tmp")) {
      if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
    }
    New-Item -ItemType Directory -Force -Path "$Root\tmp" | Out-Null
    Report-Space
    Note "Готово. Готовый браузер остался в $Root\browser; следующая сборка будет полной."
    Save-Summary
    return
  }

  if ($drive.Name -eq "C") {
    Write-Warning "Рабочая папка на диске C:. Вы просили собирать на другом диске — укажите -Root, например D:\avero-build"
  }
  if ($freeGb -lt 120 -and -not (Test-Path "$Root\chromium\src")) {
    throw "На диске $($drive.Name): свободно $freeGb ГБ, нужно не меньше 120 ГБ."
  }
  if ($Root -match '[^\x20-\x7E]') {
    throw "В пути к рабочей папке есть русские буквы или другие особые символы. Укажите путь латиницей, например D:\avero-build"
  }
  if ($Root.Length -gt 20) {
    Write-Warning "Длинный путь к рабочей папке ($($Root.Length) символов). Лучше короткий, например D:\avero-build"
  }

  # Visual Studio с компонентами C++
  $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
  if (-not (Test-Path $vswhere)) {
    throw "Не найдена Visual Studio. Установите её по инструкции (docs\BUILD-WINDOWS.md, шаг 2)."
  }
  $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 Microsoft.VisualStudio.Component.VC.ATLMFC -property installationPath
  if (-not $vs) {
    throw "В Visual Studio нет нужных компонентов C++ (MSVC и ATL/MFC). См. инструкцию, шаг 2."
  }
  $vsVersion = & $vswhere -latest -products * -property catalog_productLineVersion
  Note "Visual Studio $vsVersion`: $vs"
  # Chromium ищет Visual Studio по этим переменным.
  $env:vs2022_install = $vs
  $env:vs2026_install = $vs
  $env:GYP_MSVS_OVERRIDE_PATH = $vs

  $cdb = "${env:ProgramFiles(x86)}\Windows Kits\10\Debuggers\x64\cdb.exe"
  if (-not (Test-Path $cdb)) {
    throw "Не найдены «Debugging Tools for Windows». См. инструкцию, шаг 3."
  }

  # ------------------------------------------------------------ окружение
  # Всё временное и кэши — в рабочей папке, а не на диске C:.
  $env:TEMP = "$Root\tmp"
  $env:TMP = "$Root\tmp"
  $env:VPYTHON_VIRTUALENV_ROOT = "$Root\cache\vpython"
  $env:CIPD_CACHE_DIR = "$Root\cache\cipd"
  $env:DEPOT_TOOLS_WIN_TOOLCHAIN = "0"     # использовать установленную Visual Studio
  $env:DEPOT_TOOLS_METRICS = "0"           # не отправлять статистику в Google
  $env:PYTHONUTF8 = "0"                    # на русской Windows icacls выводит OEM-кириллицу, PYTHONUTF8=1 ломает set_lpac_acls
  $depot = "$Root\depot_tools"
  $env:PATH = "$depot;$env:PATH"

  # ------------------------------------------------------------ depot_tools
  if (-not (Test-Path "$depot\gclient.bat")) {
    Say "==> Скачиваю depot_tools (инструменты Chromium)"
    $zip = "$Root\tmp\depot_tools.zip"
    Invoke-WebRequest -Uri "https://storage.googleapis.com/chrome-infra/depot_tools.zip" -OutFile $zip -UseBasicParsing
    Expand-Archive -Path $zip -DestinationPath $depot -Force
    Remove-Item $zip
  }
  Run "Подготовка depot_tools (первый раз — несколько минут)" { & "$depot\gclient.bat" --version }

  # Настройки git, которые рекомендует Chromium для Windows.
  Run "Настройки git" {
    & "$depot\git.bat" config --global core.autocrlf false
    & "$depot\git.bat" config --global core.filemode false
    & "$depot\git.bat" config --global core.preloadindex true
    & "$depot\git.bat" config --global core.fscache true
    & "$depot\git.bat" config --global core.longpaths true
    & "$depot\git.bat" config --global branch.autosetuprebase always
  }

  # ------------------------------------------------------------ версия
  if (-not $Version) {
    $rel = Invoke-RestMethod -UseBasicParsing "https://chromiumdash.appspot.com/fetch_releases?channel=Stable&platform=Windows&num=1"
    $Version = @($rel)[0].version
  }
  if ($Version -notmatch '^\d+\.\d+\.\d+\.\d+$') {
    throw "Не удалось определить версию Chromium (получено: '$Version'). Укажите её: -Version 158.0.8127.18"
  }
  Note "Версия Chromium: $Version"

  # ------------------------------------------------------------ исходники
  $work = "$Root\chromium"
  New-Item -ItemType Directory -Force -Path $work | Out-Null
  Set-Location $work
  # Только нужная версия, без истории изменений (~30 ГБ вместо ~100 ГБ).
  @"
solutions = [{
  "name": "src",
  "url": "https://chromium.googlesource.com/chromium/src.git@refs/tags/$Version",
  "managed": False,
  "custom_deps": {},
  "custom_vars": {"checkout_pgo_profiles": False},
}]
target_os = ["win"]
"@ | Set-Content -Path "$work\.gclient" -Encoding ASCII

  if (-not $SkipSync) {
    Run "Скачивание исходников Chromium $Version (долго: 1–4 часа)" {
      & "$depot\gclient.bat" sync --nohooks --no-history --shallow -D --force --reset
    }
    Run "Подготовка исходников (hooks)" { & "$depot\gclient.bat" runhooks }
  }

  # Сжимаем один раз на каждую версию исходников (повторный проход по сотням
  # тысяч файлов на HDD занял бы лишние полчаса).
  $compactMark = "$Root\cache\compacted-$Version"
  if ($Compact -and -not (Test-Path $compactMark)) {
    # Сжатие NTFS: файлы остаются обычными, Windows распаковывает их на лету.
    # Папку сборки (out) не сжимаем — туда идёт постоянная запись.
    Say "==> Сжатие исходников (около часа)"
    $t0 = Get-Date
    $before = (Get-PSDrive $drive.Name).Free
    $old = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    $targets = @(Get-ChildItem "$work\src" -Directory | Where-Object Name -ne "out" |
                 ForEach-Object FullName) + "$Root\depot_tools"
    foreach ($dir in $targets) {
      Write-Host "  $dir"
      & compact.exe /c /s:"$dir" /i /q | Out-Null
    }
    & compact.exe /c /i /q "$work\src\*" | Out-Null      # файлы в корне src
    $ErrorActionPreference = $old
    $savedGb = [math]::Round(((Get-PSDrive $drive.Name).Free - $before) / 1GB)
    Note ("Готово: сжатие — {0} мин., освобождено {1} ГБ" -f `
          [math]::Round(((Get-Date) - $t0).TotalMinutes, 1), $savedGb)
    New-Item -ItemType File -Force -Path $compactMark | Out-Null
  }

  # ------------------------------------------------------------ настройки сборки
  Set-Location "$work\src"
  $out = "out\Avero"
  New-Item -ItemType Directory -Force -Path $out | Out-Null
  @"
# Avero — настройки сборки Chromium.
is_debug = false
is_component_build = false
is_official_build = false
dcheck_always_on = false
# Без отладочных символов: меньше места и быстрее сборка.
symbol_level = 0
blink_symbol_level = 0
v8_symbol_level = 0
chrome_pgo_phase = 0
# Видео: H.264, AAC и защищённое видео (Widevine скачивается у Google).
proprietary_codecs = true
ffmpeg_branding = "Chrome"
enable_widevine = true
# Используем локальный ninja (siso может отсутствовать при shallow sync).
use_siso = false
"@ | Set-Content -Path "$out\args.gn" -Encoding ASCII

  Run "Настройка сборки (gn gen)" { & "$depot\gn.bat" gen $out }

  # ------------------------------------------------------------ сборка
  Run "Сборка Chromium (долго: 6–30 часов в первый раз)" {
    & "$depot\autoninja.bat" -C $out chrome -j $Jobs
  }

  # ------------------------------------------------------------ готовый браузер
  # Копируем только файлы, нужные для запуска (~0,5 ГБ), в отдельную папку:
  # так браузер работает и после удаления промежуточных файлов (-Clean).
  Say "==> Копирую готовый браузер в $Root\browser"
  $browser = "$Root\browser"
  if (Test-Path $browser) { Remove-Item -Recurse -Force $browser }
  New-Item -ItemType Directory -Force -Path $browser | Out-Null
  Get-ChildItem "$work\src\$out" -File |
    Where-Object { $_.Extension -in ".exe", ".dll", ".pak", ".bin", ".dat", ".manifest", ".json" } |
    Copy-Item -Destination $browser
  foreach ($dir in @("locales", "MEIPreload", "PrivacySandboxAttestationsPreloaded")) {
    if (Test-Path "$work\src\$out\$dir") {
      Copy-Item -Recurse "$work\src\$out\$dir" "$browser\$dir"
    }
  }
  # Временные файлы сборки больше не нужны.
  Get-ChildItem "$Root\tmp" -Force -ErrorAction SilentlyContinue | Remove-Item -Recurse -Force -ErrorAction SilentlyContinue

  # ------------------------------------------------------------ итог
  $total = [math]::Round(((Get-Date) - $started).TotalHours, 1)
  $usedGb = $freeGb - [math]::Round((Get-PSDrive $drive.Name).Free / 1GB)
  Note "УСПЕХ. Всего: $total ч. За этот запуск занято на диске: $usedGb ГБ."
  Report-Space
  Save-Summary

  # Файл для запуска собранного Chromium с отдельным тестовым профилем
  # и страницей проверки видео (всё в рабочей папке, путь латиницей).
  Copy-Item "$PSScriptRoot\codecs-test.html" "$Root\codecs-test.html" -Force
  $chrome = "$browser\chrome.exe"
  $page = "file:///" + ("$Root\codecs-test.html" -replace '\\', '/')
  @"
@echo off
start "" "$chrome" --user-data-dir="$Root\test-profile" "$page"
"@ | Set-Content -Path "$Root\run-test-chromium.cmd" -Encoding ASCII

  Write-Host ""
  Write-Host "Готово! Сейчас откроется собранный Chromium со страницей проверки видео." -ForegroundColor Green
  Write-Host "Потом его можно запускать файлом $Root\run-test-chromium.cmd" -ForegroundColor Green
  Write-Host "Пришлите мне файл $summaryPath" -ForegroundColor Green
  Write-Host "Освободить ~20–40 ГБ (следующая сборка будет полной): запустите эту же команду с -Clean" -ForegroundColor Green
  & "$Root\run-test-chromium.cmd"
}
catch {
  Note "ОСТАНОВЛЕНО: $($_.Exception.Message)"
  Save-Summary
  Write-Host ""
  Write-Host $_.Exception.Message -ForegroundColor Red
  Write-Host "Пришлите мне файлы $summaryPath и $logPath" -ForegroundColor Yellow
  $failed = $true
}
finally {
  [void][Avero.Power]::SetThreadExecutionState([uint32]2147483648)  # ES_CONTINUOUS — сон снова разрешён
  $log.Close()
}
if ($failed) { exit 1 }
