; Установщик Avero (Inno Setup 6).
;
; Сборка (делает GitHub Actions, см. .github/workflows/build-windows.yml):
;   iscc /DAppVersion=0.6.0 installer\avero.iss   (файлы — из package\Avero)
;
; Устанавливает для текущего пользователя, без прав администратора:
;   программа — %LOCALAPPDATA%\Programs\Avero,
;   профиль (закладки, пароли, настройки) — %LOCALAPPDATA%\Avero\User Data
;   (его создаёт сам браузер; при обновлении не трогается).
; Регистрирует Avero как браузер (можно выбрать браузером по умолчанию).

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef PackageDir
  #define PackageDir "..\package\Avero"
#endif

[Setup]
; Постоянный идентификатор программы (по нему обновление находит старую версию).
AppId={{E8DEF25B-EE71-40F9-ACD9-F73EAF73ADDD}
AppName=Avero
AppVersion={#AppVersion}
AppVerName=Avero {#AppVersion}
AppPublisher=Avero
AppPublisherURL=https://github.com/pinesjopa-prog/Avero
VersionInfoVersion={#AppVersion}
VersionInfoProductName=Avero
VersionInfoDescription=Установщик Avero
PrivilegesRequired=lowest
DefaultDirName={autopf}\Avero
DisableProgramGroupPage=yes
DisableDirPage=auto
DisableReadyPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
OutputDir=..\dist
OutputBaseFilename=Avero-Setup-{#AppVersion}
SetupIconFile=..\resources\icon.ico
UninstallDisplayIcon={app}\Avero.exe
UninstallDisplayName=Avero
WizardStyle=modern
Compression=lzma2/ultra64
SolidCompression=yes
; Закрыть запущенный Avero перед обновлением.
CloseApplications=yes
RestartApplications=no
ChangesAssociations=yes

[Languages]
Name: "ru"; MessagesFile: "compiler:Languages\Russian.isl"

[Tasks]
Name: "desktopicon"; Description: "Значок на рабочем столе"; GroupDescription: "Значки:"

[InstallDelete]
; Старые версии встроенных расширений, языковых файлов и движка (включая файлы CEF из 0.6.x)
; удаляются перед распаковкой новой версии. Профиль (%LOCALAPPDATA%\Avero\User Data) не трогается.
Type: filesandordirs; Name: "{app}\avero_ext"
Type: filesandordirs; Name: "{app}\avero_ui"
Type: filesandordirs; Name: "{app}\avero_ubol"
Type: filesandordirs; Name: "{app}\avero-mcp"
Type: filesandordirs; Name: "{app}\locales"
Type: filesandordirs; Name: "{app}\licenses"
Type: filesandordirs; Name: "{app}\MEIPreload"
Type: filesandordirs; Name: "{app}\PrivacySandboxAttestationsPreloaded"
Type: files; Name: "{app}\Avero.dll"
Type: files; Name: "{app}\libcef.dll"
Type: files; Name: "{app}\cef*.pak"
Type: files; Name: "{app}\chrome*.pak"
Type: files; Name: "{app}\resources.pak"
Type: files; Name: "{app}\snapshot_blob.bin"
Type: files; Name: "{app}\v8_context_snapshot.bin"
Type: files; Name: "{app}\chrome.dll"
Type: files; Name: "{app}\chrome_elf.dll"
Type: files; Name: "{app}\chrome_wer.dll"
Type: files; Name: "{app}\d3dcompiler_47.dll"
Type: files; Name: "{app}\dxcompiler.dll"
Type: files; Name: "{app}\dxil.dll"
Type: files; Name: "{app}\eventlog_provider.dll"
Type: files; Name: "{app}\libEGL.dll"
Type: files; Name: "{app}\libGLESv2.dll"
Type: files; Name: "{app}\vk_swiftshader.dll"
Type: files; Name: "{app}\vulkan-1.dll"
; Удаляем случайные отладочные/сборочные файлы из старых версий <= 0.9.5 (не трогая чужие DLL)
Type: files; Name: "{app}\VkLayer_khronos_validation.dll"
Type: files; Name: "{app}\VkICD_mock_icd.dll"
Type: files; Name: "{app}\msdia140.dll"
Type: files; Name: "{app}\symsrv.dll"
Type: files; Name: "{app}\dbgcore.dll"
Type: files; Name: "{app}\dbghelp.dll"
Type: files; Name: "{app}\elevated_tracing_service.exe"
Type: files; Name: "{app}\generate_colors_info.exe"
Type: files; Name: "{app}\nasm.exe"
Type: files; Name: "{app}\protoc-gen-js.exe"
Type: files; Name: "{app}\protozero_descriptor_diff.exe"
Type: files; Name: "{app}\protozero_plugin.exe"
Type: files; Name: "{app}\proto_extras_plugin.exe"
Type: files; Name: "{app}\root_store_tool.exe"
Type: files; Name: "{app}\signer_set_tool.exe"
Type: files; Name: "{app}\brotli.exe"
Type: files; Name: "{app}\*_generator.exe"
Type: files; Name: "{app}\cppgen_plugin.exe"
Type: files; Name: "{app}\158.*.manifest"
Type: files; Name: "{app}\159.*.manifest"
; Сбрасываем кэшированную иконку профиля (чтобы на панели задач сразу обновилась иконка Avero).
Type: files; Name: "{localappdata}\Avero\User Data\Default\Google Profile.ico"

[Files]
Source: "{#PackageDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\Avero"; Filename: "{app}\Avero.exe"; Comment: "Браузер Avero"
Name: "{autodesktop}\Avero"; Filename: "{app}\Avero.exe"; Comment: "Браузер Avero"; Tasks: desktopicon

[Registry]
; ---- Типы «ссылка» и «веб-страница», которые открывает Avero ----
; --single-argument: всё после него — один адрес (защита от подстановки
; параметров в специально составленной ссылке).
Root: HKA; Subkey: "Software\Classes\AveroURL"; ValueType: string; ValueName: ""; ValueData: "Avero URL"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\AveroURL"; ValueType: string; ValueName: "URL Protocol"; ValueData: ""
Root: HKA; Subkey: "Software\Classes\AveroURL\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\Avero.exe,0"
Root: HKA; Subkey: "Software\Classes\AveroURL\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\Avero.exe"" --single-argument %1"
Root: HKA; Subkey: "Software\Classes\AveroHTML"; ValueType: string; ValueName: ""; ValueData: "Веб-страница Avero"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\AveroHTML\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\Avero.exe,0"
Root: HKA; Subkey: "Software\Classes\AveroHTML\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\Avero.exe"" --single-argument %1"

; ---- Avero в списке браузеров Windows («Приложения по умолчанию») ----
Root: HKA; Subkey: "Software\Clients\StartMenuInternet\Avero"; ValueType: string; ValueName: ""; ValueData: "Avero"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Clients\StartMenuInternet\Avero\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\Avero.exe,0"
Root: HKA; Subkey: "Software\Clients\StartMenuInternet\Avero\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\Avero.exe"""
Root: HKA; Subkey: "Software\Clients\StartMenuInternet\Avero\Capabilities"; ValueType: string; ValueName: "ApplicationName"; ValueData: "Avero"
Root: HKA; Subkey: "Software\Clients\StartMenuInternet\Avero\Capabilities"; ValueType: string; ValueName: "ApplicationDescription"; ValueData: "Браузер Avero: приватность, минимализм, экономия"
Root: HKA; Subkey: "Software\Clients\StartMenuInternet\Avero\Capabilities"; ValueType: string; ValueName: "ApplicationIcon"; ValueData: "{app}\Avero.exe,0"
Root: HKA; Subkey: "Software\Clients\StartMenuInternet\Avero\Capabilities\StartMenu"; ValueType: string; ValueName: "StartMenuInternet"; ValueData: "Avero"
Root: HKA; Subkey: "Software\Clients\StartMenuInternet\Avero\Capabilities\URLAssociations"; ValueType: string; ValueName: "http"; ValueData: "AveroURL"
Root: HKA; Subkey: "Software\Clients\StartMenuInternet\Avero\Capabilities\URLAssociations"; ValueType: string; ValueName: "https"; ValueData: "AveroURL"
Root: HKA; Subkey: "Software\Clients\StartMenuInternet\Avero\Capabilities\FileAssociations"; ValueType: string; ValueName: ".htm"; ValueData: "AveroHTML"
Root: HKA; Subkey: "Software\Clients\StartMenuInternet\Avero\Capabilities\FileAssociations"; ValueType: string; ValueName: ".html"; ValueData: "AveroHTML"
Root: HKA; Subkey: "Software\Clients\StartMenuInternet\Avero\Capabilities\FileAssociations"; ValueType: string; ValueName: ".shtml"; ValueData: "AveroHTML"
Root: HKA; Subkey: "Software\Clients\StartMenuInternet\Avero\Capabilities\FileAssociations"; ValueType: string; ValueName: ".xhtml"; ValueData: "AveroHTML"
Root: HKA; Subkey: "Software\Clients\StartMenuInternet\Avero\Capabilities\FileAssociations"; ValueType: string; ValueName: ".svg"; ValueData: "AveroHTML"
Root: HKA; Subkey: "Software\Clients\StartMenuInternet\Avero\Capabilities\FileAssociations"; ValueType: string; ValueName: ".webp"; ValueData: "AveroHTML"
Root: HKA; Subkey: "Software\Clients\StartMenuInternet\Avero\Capabilities\FileAssociations"; ValueType: string; ValueName: ".pdf"; ValueData: "AveroHTML"
Root: HKA; Subkey: "Software\RegisteredApplications"; ValueType: string; ValueName: "Avero"; ValueData: "Software\Clients\StartMenuInternet\Avero\Capabilities"; Flags: uninsdeletevalue

; ---- Пункт «Открыть с помощью → Avero» для веб-страниц и PDF ----
Root: HKA; Subkey: "Software\Classes\.htm\OpenWithProgids"; ValueType: string; ValueName: "AveroHTML"; ValueData: ""; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\.html\OpenWithProgids"; ValueType: string; ValueName: "AveroHTML"; ValueData: ""; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\.pdf\OpenWithProgids"; ValueType: string; ValueName: "AveroHTML"; ValueData: ""; Flags: uninsdeletevalue

[Run]
Filename: "{app}\Avero.exe"; Description: "Запустить Avero"; Flags: nowait postinstall skipifsilent
; Windows не разрешает программам самим становиться браузером по умолчанию —
; открываем нужную страницу параметров, там достаточно одного нажатия.
Filename: "ms-settings:defaultapps?registeredAppUser=Avero"; Description: "Сделать Avero браузером по умолчанию"; Flags: shellexec nowait postinstall skipifsilent unchecked

[Code]
// При удалении — спросить, удалять ли данные (закладки, пароли, история, настройки).
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  DataDir: String;
begin
  if CurUninstallStep = usPostUninstall then
  begin
    DataDir := ExpandConstant('{localappdata}\Avero');
    if (not UninstallSilent) and DirExists(DataDir) then
      if MsgBox('Удалить также данные Avero (закладки, сохранённые пароли, историю и настройки)?'
                + #13#10#13#10 + 'Если вы собираетесь установить Avero снова, нажмите «Нет».',
                mbConfirmation, MB_YESNO or MB_DEFBUTTON2) = IDYES then
        DelTree(DataDir, True, True, True);
  end;
end;
