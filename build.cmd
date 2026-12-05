@echo off
setlocal
pushd "%~dp0"
rem This entry point only builds the ASI plugin; it never installs or runs it.
if not "%~1"=="" (
  echo Usage: build.cmd
  popd
  exit /b 2
)
where cl.exe >nul 2>nul
rem Reuse an x64 Native Tools environment, or find the installed C++ toolchain.
if errorlevel 1 (
  set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
  call :find_compiler
  if errorlevel 1 (
    popd
    exit /b 1
  )
)
if not exist build mkdir build
rem Embed the shipping INI as the single source of defaults for upgrades.
rc /nologo /fo build\DefaultConfig.res src\DefaultConfig.rc
if errorlevel 1 goto failed
rem Dear ImGui and its Windows/D3D11 backends are statically compiled into the ASI.
cl /nologo /utf-8 /std:c++17 /O2 /W3 /MT /EHsc /c /Ivendor\imgui /DIMGUI_USE_WCHAR32 /DIMGUI_IMPL_WIN32_DISABLE_GAMEPAD vendor\imgui\imgui.cpp vendor\imgui\imgui_draw.cpp vendor\imgui\imgui_widgets.cpp vendor\imgui\imgui_tables.cpp vendor\imgui\backends\imgui_impl_win32.cpp vendor\imgui\backends\imgui_impl_dx11.cpp /Fobuild\
if errorlevel 1 goto failed
lib /nologo /OUT:build\DearImGui.lib build\imgui.obj build\imgui_draw.obj build\imgui_widgets.obj build\imgui_tables.obj build\imgui_impl_win32.obj build\imgui_impl_dx11.obj
if errorlevel 1 goto failed
rem MinHook is compiled from the pinned x64 C sources; no extra runtime DLL is needed.
cl /nologo /O2 /W3 /MT /c vendor\minhook\src\buffer.c vendor\minhook\src\hook.c vendor\minhook\src\trampoline.c vendor\minhook\src\hde\hde64.c /Fobuild\
if errorlevel 1 goto failed
rem /utf-8 supports Chinese source comments; /MT embeds the C/C++ runtime.
cl /nologo /utf-8 /std:c++17 /O2 /W4 /MT /LD /EHsc /Ivendor\imgui /DIMGUI_USE_WCHAR32 src\CohabitationGateExperiment.cpp src\ConfigDefaults.cpp src\ConditionTarget.cpp src\MarriageCommit.cpp src\PartnerRuntime.cpp src\BeautyPicker.cpp src\PartnerManager.cpp src\PartnerHotkey.cpp src\PartnerSummon.cpp src\UiLanguage.cpp src\UiGamepad.cpp src\UiImGui.cpp /Fobuild\ /link user32.lib d3d11.lib xinput.lib build\DefaultConfig.res build\buffer.obj build\hook.obj build\trampoline.obj build\hde64.obj build\DearImGui.lib /OUT:build\CohabitationGateExperiment.asi
if errorlevel 1 goto failed
copy /Y config\CohabitationGateExperiment.ini build\CohabitationGateExperiment.ini >nul
copy /Y vendor\minhook\LICENSE.txt build\MinHook-LICENSE.txt >nul
copy /Y vendor\imgui\LICENSE.txt build\DearImGui-LICENSE.txt >nul
echo Built build\CohabitationGateExperiment.asi. No files installed into the game.
popd
exit /b 0

:find_compiler
if not exist "%VSWHERE%" (
  echo Install Visual Studio Build Tools with Desktop development with C++, or use an x64 Native Tools prompt.
  exit /b 1
)
for /f "usebackq delims=" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "TASK_VS_INSTALL=%%I"
if not defined TASK_VS_INSTALL (
  echo No Visual Studio C++ x64 toolchain found.
  exit /b 1
)
call "%TASK_VS_INSTALL%\VC\Auxiliary\Build\vcvars64.bat" >nul
exit /b %errorlevel%

:failed
popd
exit /b 1
