@echo off
setlocal
pushd "%~dp0.."
if not "%~2"=="" goto usage
where cl.exe >nul 2>nul
if errorlevel 1 call :compiler
if errorlevel 1 goto failed
call build.cmd
if errorlevel 1 goto failed
cl /nologo /utf-8 /std:c++17 /O2 /W4 /MT /EHsc tests\ConfigDefaultsTests.cpp src\ConfigDefaults.cpp /Fobuild\ /link build\DefaultConfig.res /OUT:build\ConfigDefaultsTests.exe
if errorlevel 1 goto failed
build\ConfigDefaultsTests.exe
if not "%errorlevel%"=="0" goto failed
cl /nologo /utf-8 /std:c++17 /O2 /W4 /MT /EHsc tests\PartnerSummonTests.cpp /Fobuild\ /link user32.lib build\buffer.obj build\hook.obj build\trampoline.obj build\hde64.obj /OUT:build\PartnerSummonTests.exe
if errorlevel 1 goto failed
build\PartnerSummonTests.exe
if not "%errorlevel%"=="0" goto failed
cl /nologo /utf-8 /std:c++17 /O2 /W4 /MT /EHsc tests\SelectedPartnerSpawnTests.cpp build\ConditionTarget.obj /Fobuild\ /link user32.lib build\buffer.obj build\hook.obj build\trampoline.obj build\hde64.obj /OUT:build\SelectedPartnerSpawnTests.exe
if errorlevel 1 goto failed
build\SelectedPartnerSpawnTests.exe
if not "%errorlevel%"=="0" goto failed
cl /nologo /utf-8 /std:c++17 /O2 /W4 /MT /EHsc /DIMGUI_USE_WCHAR32 tests\PartnerManagerTests.cpp build\PartnerHotkey.obj build\UiLanguage.obj build\UiGamepad.obj build\UiImGui.obj /Fobuild\ /link user32.lib xinput.lib d3d11.lib build\DearImGui.lib /OUT:build\PartnerManagerTests.exe
if errorlevel 1 goto failed
build\PartnerManagerTests.exe
if not "%errorlevel%"=="0" goto failed
cl /nologo /utf-8 /std:c++17 /O2 /W4 /MT /EHsc /DIMGUI_USE_WCHAR32 tests\BeautyPickerTests.cpp build\PartnerHotkey.obj build\UiLanguage.obj build\UiGamepad.obj build\UiImGui.obj /Fobuild\ /link user32.lib xinput.lib d3d11.lib build\DearImGui.lib build\buffer.obj build\hook.obj build\trampoline.obj build\hde64.obj /OUT:build\BeautyPickerTests.exe
if errorlevel 1 goto failed
build\BeautyPickerTests.exe
if not "%errorlevel%"=="0" goto failed
if "%~1"=="" goto passed
cl /nologo /utf-8 /std:c++17 /O2 /W4 /MT /EHsc tests\NameTargetProbe.cpp src\ConditionTarget.cpp build\hde64.obj /Fobuild\ /link /BASE:0x180000000 /DYNAMICBASE:NO /OUT:build\NameTargetProbe.exe
if errorlevel 1 goto failed
build\NameTargetProbe.exe "%~1"
if not "%errorlevel%"=="0" goto failed
:passed
popd
exit /b 0
:compiler
set "TASK_VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%TASK_VSWHERE%" exit /b 1
for /f "usebackq delims=" %%I in (`"%TASK_VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "TASK_VS_INSTALL=%%I"
if not defined TASK_VS_INSTALL exit /b 1
call "%TASK_VS_INSTALL%\VC\Auxiliary\Build\vcvars64.bat" >nul
exit /b %errorlevel%
:usage
echo Usage: tests\run.cmd [path-to-CrimsonDesert.exe]
:failed
popd
exit /b 1
