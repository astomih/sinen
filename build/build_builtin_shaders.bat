@echo off
setlocal
set "output=%~dp0msvc2026-release"
if not exist "%output%\sinen.exe" exit /b 1
if not exist "%output%\shader_compiler.dll" exit /b 1
set "slang=%output%\slang-compiler.dll"
if not exist "%slang%" set "slang=%output%\vendor\slang-compiler.dll"
if not exist "%slang%" exit /b 1
pushd "%~dp0..\src\gpu\shader\default" || exit /b 1
set "stagedPlugin="
set "stagedSlang="
set "result=1"
if not exist shader_compiler.dll (
  copy "%output%\shader_compiler.dll" shader_compiler.dll >nul
  if errorlevel 1 goto cleanup
  set "stagedPlugin=1"
)
if not exist slang-compiler.dll (
  copy "%slang%" slang-compiler.dll >nul
  if errorlevel 1 goto cleanup
  set "stagedSlang=1"
)
start "" /wait "%output%\sinen.exe"
set "result=%errorlevel%"
:cleanup
if defined stagedSlang del /q slang-compiler.dll
if defined stagedPlugin del /q shader_compiler.dll
popd
exit /b %result%
