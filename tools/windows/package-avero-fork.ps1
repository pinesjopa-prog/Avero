<#
  Avero — сборка и упаковка Avero на базе собственного форка Chromium (Windows).

  Накладывает модуль chrome/browser/avero/, иконку и патч на <Root>\chromium\src,
  выполняет инкрементальную сборку chrome (обычно 2–5 минут после первой сборки),
  скачивает свежий uBlock Origin Lite и упаковывает готовый браузер в <Root>\avero-browser.

  Запуск:
    powershell -ExecutionPolicy Bypass -File tools\windows\package-avero-fork.ps1 -Root D:\avero-build
#>
param(
  [string]$Root = "D:\avero-build",
  [int]$Jobs = 5,
  [switch]$SkipBuild
)

$ErrorActionPreference = "Stop"
$Repo = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot "..\.."))
$Src = Join-Path $Root "chromium\src"
$Out = Join-Path $Src "out\Avero"
$Dest = Join-Path $Root "avero-browser"

if (-not (Test-Path "$Src\BUILD.gn")) {
  throw "Не найдены исходники Chromium в $Src. Сначала запустите tools\windows\build-chromium.ps1"
}

# 1. Копируем модуль chrome/browser/avero/ и все иконки/логотипы Avero
New-Item -ItemType Directory -Force -Path "$Src\chrome\browser\avero" | Out-Null
Copy-Item -Force "$Repo\fork\chrome\browser\avero\*" "$Src\chrome\browser\avero\"
& "$PSScriptRoot\brand-chromium-icons.ps1" -Src $Src -Repo $Repo
# Сбрасываем кэш .res, чтобы ninja гарантированно пересобрал ресурсы с актуальной иконкой Avero.
Remove-Item -Force -ErrorAction SilentlyContinue `
  "$Out\obj\chrome\app\chrome_dll_resources\chrome_dll.res", `
  "$Out\obj\chrome\chrome_initial\chrome_exe.res"

# 2. Применяем патч (если ещё не применён)
$patch = "$Repo\fork\patches\chromium-avero.patch"
git -C $Src apply --reverse --check $patch 2>$null
if ($LASTEXITCODE -ne 0) {
  Write-Host "==> Применяю патч $patch" -ForegroundColor Cyan
  git -C $Src apply $patch
  if ($LASTEXITCODE -ne 0) { throw "Не удалось применить патч $patch" }
} else {
  Write-Host "==> Патч уже применён" -ForegroundColor DarkGray
}

# 3. Инкрементальная сборка
if (-not $SkipBuild) {
  $env:TEMP = "$Root\tmp"
  $env:TMP = "$Root\tmp"
  $env:VPYTHON_VIRTUALENV_ROOT = "$Root\cache\vpython"
  $env:CIPD_CACHE_DIR = "$Root\cache\cipd"
  $env:DEPOT_TOOLS_WIN_TOOLCHAIN = "0"
  $env:DEPOT_TOOLS_METRICS = "0"
  $env:DEPOT_TOOLS_UPDATE = "0"
  $env:PYTHONUTF8 = "0"
  $env:PATH = "$Root\depot_tools;$env:PATH"

  $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
  $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 Microsoft.VisualStudio.Component.VC.ATLMFC -property installationPath
  if ($vs) {
    $env:vs2022_install = $vs
    $env:vs2026_install = $vs
    $env:GYP_MSVS_OVERRIDE_PATH = $vs
  }

  Write-Host "==> Сборка Chromium (autoninja -j $Jobs)" -ForegroundColor Cyan
  Push-Location $Src
  try {
    & "$Root\depot_tools\autoninja.bat" -C out\Avero chrome -j $Jobs
    if ($LASTEXITCODE -ne 0) { throw "Сборка завершилась с кодом $LASTEXITCODE" }
  } finally {
    Pop-Location
  }
}

# 4. Блокировщик uBlock Origin Lite
$ubol = "$Repo\third_party\ubol"
if (-not (Test-Path "$ubol\manifest.json")) {
  Write-Host "==> Скачиваю uBlock Origin Lite" -ForegroundColor Cyan
  python "$Repo\tools\fetch_ubol.py" $ubol
  if ($LASTEXITCODE -ne 0) { throw "Не удалось скачать uBlock Origin Lite" }
}

# 5. Упаковка готового браузера
Write-Host "==> Упаковываю Avero в $Dest" -ForegroundColor Cyan
if (Test-Path $Dest) { Remove-Item -Recurse -Force $Dest }
New-Item -ItemType Directory -Force -Path $Dest | Out-Null

# Копируем только нужные для запуска браузера файлы (без утилит сборки и .pak.info).
$skipExePattern = '^(llvm-tblgen|clang-tblgen|flatc|protoc|mksnapshot|brotli|cppgen_plugin|.*_generator|.*_test|.*_unittests|.*_fuzzer|transport_security_state_generator|top_domain_generator|make_top_domain_list_variables|character_data_generator|bytecode_builtins_list_generator|v8_context_snapshot_generator|torque|gen-regexp-special-case|gn|ninja|siso)\.exe$'
Get-ChildItem $Out -File |
  Where-Object {
    $_.Extension -in ".exe", ".dll", ".pak", ".bin", ".dat", ".manifest", ".json" -and
    $_.Name -notmatch $skipExePattern
  } |
  Copy-Item -Destination $Dest

foreach ($dir in @("locales", "MEIPreload", "PrivacySandboxAttestationsPreloaded")) {
  if (Test-Path "$Out\$dir") {
    Copy-Item -Recurse "$Out\$dir" "$Dest\$dir"
  }
}
# Удаляем отладочные .pak.info из locales
Get-ChildItem "$Dest\locales" -Filter "*.pak.info" -ErrorAction SilentlyContinue | Remove-Item -Force

Move-Item -Force "$Dest\chrome.exe" "$Dest\Avero.exe"

New-Item -ItemType Directory -Force -Path "$Dest\avero_ui" | Out-Null
Copy-Item -Recurse "$Repo\resources\ui\*" "$Dest\avero_ui\"
Copy-Item -Force "$Repo\resources\icon.png" "$Dest\avero_ui\icon.png"
Copy-Item -Force "$Repo\VERSION" "$Dest\avero_ui\version.txt"
Copy-Item -Recurse $ubol "$Dest\avero_ubol"
Copy-Item -Force "$Repo\resources\THIRD_PARTY_NOTICES.txt" "$Dest\THIRD_PARTY_NOTICES.txt"

python "$Repo\tools\brand_paks.py" "$Dest\locales"
if ($LASTEXITCODE -ne 0) { throw "Ошибка brand_paks.py" }

@"
@echo off
start "" "$Dest\Avero.exe"
"@ | Set-Content -Path "$Root\run-avero.cmd" -Encoding ASCII

$sizeMb = [math]::Round(((Get-ChildItem $Dest -Recurse -File | Measure-Object Length -Sum).Sum) / 1MB, 1)
Write-Host "Готово! Avero упакован в $Dest ($sizeMb МБ). Запуск: $Root\run-avero.cmd" -ForegroundColor Green
