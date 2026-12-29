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

# 4. Блокировщик uBlock Origin Lite (обновляем перед каждой сборкой, с fallback на кэш)
$ubol = "$Repo\third_party\ubol"
Write-Host "==> Обновляю uBlock Origin Lite" -ForegroundColor Cyan
$ubolTmp = "$Repo\third_party\ubol_new"
if (Test-Path $ubolTmp) { Remove-Item -Recurse -Force $ubolTmp }
python "$Repo\tools\fetch_ubol.py" $ubolTmp
if ($LASTEXITCODE -eq 0 -and (Test-Path "$ubolTmp\manifest.json")) {
  if (Test-Path $ubol) { Remove-Item -Recurse -Force $ubol }
  Move-Item -Force $ubolTmp $ubol
} elseif (Test-Path "$ubol\manifest.json") {
  Write-Warning "Не удалось обновить uBlock Origin Lite — использую существующую копию"
  if (Test-Path $ubolTmp) { Remove-Item -Recurse -Force $ubolTmp }
} else {
  throw "Не удалось скачать uBlock Origin Lite"
}

# 5. Упаковка готового браузера (строгий белый список runtime-файлов без утилит сборки)
Write-Host "==> Упаковываю Avero в $Dest" -ForegroundColor Cyan
if (Test-Path $Dest) { Remove-Item -Recurse -Force $Dest }
New-Item -ItemType Directory -Force -Path $Dest | Out-Null

$allowExact = @(
  "chrome.exe",
  "chrome.dll",
  "chrome_elf.dll",
  "chrome_proxy.exe",
  "chrome_pwa_launcher.exe",
  "chrome_wer.dll",
  "d3dcompiler_47.dll",
  "dxcompiler.dll",
  "dxil.dll",
  "elevation_service.exe",
  "eventlog_provider.dll",
  "icudtl.dat",
  "libEGL.dll",
  "libGLESv2.dll",
  "notification_helper.exe",
  "resources.pak",
  "chrome_100_percent.pak",
  "chrome_200_percent.pak",
  "v8_context_snapshot.bin",
  "snapshot_blob.bin",
  "vk_swiftshader.dll",
  "vk_swiftshader_icd.json",
  "vulkan-1.dll",
  "msvcp140.dll",
  "msvcp140_atomic_wait.dll",
  "vccorlib140.dll",
  "vcruntime140.dll",
  "vcruntime140_1.dll"
)
foreach ($name in $allowExact) {
  $srcFile = Join-Path $Out $name
  if (Test-Path $srcFile) { Copy-Item -Force $srcFile $Dest }
}
# Версионный .manifest Chromium (например, 158.0.8127.89.manifest)
Get-ChildItem $Out -File -Filter "*.manifest" |
  Where-Object { $_.Name -match '^\d+\.\d+\.\d+\.\d+\.manifest$' } |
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

# Собираем лёгкий нативный MCP-переходник (avero-mcp.exe, без зависимостей)
$mcpSrc = "$Repo\tools\avero-mcp\avero_mcp.cpp"
if (Test-Path $mcpSrc) {
  Write-Host "==> Собираю avero-mcp.exe" -ForegroundColor Cyan
  $mcpOutDir = "$Dest\avero-mcp"
  New-Item -ItemType Directory -Force -Path $mcpOutDir | Out-Null
  $vswhereMcp = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
  $vsMcp = & $vswhereMcp -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
  $vcvars = Join-Path $vsMcp "VC\Auxiliary\Build\vcvars64.bat"
  $mcpExe = Join-Path $mcpOutDir "avero-mcp.exe"
  $mcpObj = Join-Path "$Root\tmp" "avero_mcp.obj"
  cmd.exe /c "`"$vcvars`" >nul && cl.exe /nologo /O2 /EHsc /std:c++17 /MT `"$mcpSrc`" /Fo`"$mcpObj`" winhttp.lib /Fe:`"$mcpExe`""
  if ($LASTEXITCODE -ne 0 -or -not (Test-Path $mcpExe)) {
    throw "Не удалось собрать avero-mcp.exe"
  }
}

python "$Repo\tools\brand_paks.py" "$Dest\locales"
if ($LASTEXITCODE -ne 0) { throw "Ошибка brand_paks.py" }

@"
@echo off
start "" "$Dest\Avero.exe"
"@ | Set-Content -Path "$Root\run-avero.cmd" -Encoding ASCII

$sizeMb = [math]::Round(((Get-ChildItem $Dest -Recurse -File | Measure-Object Length -Sum).Sum) / 1MB, 1)
Write-Host "Готово! Avero упакован в $Dest ($sizeMb МБ). Запуск: $Root\run-avero.cmd" -ForegroundColor Green
