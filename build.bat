@echo off
setlocal

if defined Compiler (
    call :CheckVersion "%Compiler%" || exit /b 1
) else (
    for /f "delims=" %%I in ('where g++ 2^>nul') do call :TryCompiler "%%I"
    if not defined Compiler if exist "D:\GCC\bin\g++.exe" call :TryCompiler "D:\GCC\bin\g++.exe"
)

if not defined Compiler (
    echo [Error] GCC 15+ not found in PATH ^(set Compiler=path\to\g++.exe^).
    exit /b 1
)

set "Flags=-O3 -std=c++23 -pthread -fmodules -ffunction-sections -fdata-sections -DUNICODE -D_UNICODE"
set "LinkFlags=-O3 -pthread -Wl,--gc-sections -s"
set "Libraries=-static -lopengl32 -lgdi32 -lshell32 -lwinmm -ladvapi32"
set "Output=bin\engine.exe"

if /i "%~1"=="clean" (
    if exist build rmdir /s /q build
    if exist gcm.cache rmdir /s /q gcm.cache
    if exist engine.exe del /f /q engine.exe
    echo [Clean] Done.
    exit /b 0
)

echo [Compiler] %Compiler%
if not exist build\bin mkdir build\bin
pushd build || exit /b 1

if not exist gcm.cache\std.gcm (
    echo [Std] Compiling bits/std.cc...
    "%Compiler%" %Flags% -fsearch-include-path -c bits/std.cc -o std.o || exit /b 1
)

call :Compile ..\src\core\text.cppm       core_text.o     || exit /b 1
call :Compile ..\src\core\defaults.cppm   core_defaults.o || exit /b 1
call :Compile ..\src\core\gimbal.cppm     core_gimbal.o   || exit /b 1
call :Compile ..\src\core\audio.cppm      core_audio.o    || exit /b 1
call :Compile ..\src\core\script.cppm     core_script.o   || exit /b 1
call :Compile ..\src\core\subtitle.cppm   core_subtitle.o || exit /b 1
call :Compile ..\src\host\platform.cppm   host_platform.o || exit /b 1
call :Compile ..\src\host\system.cppm     host_system.o   || exit /b 1
call :Compile ..\src\host\project.cppm    host_project.o  || exit /b 1
call :Compile ..\src\host\media.cppm      host_media.o    || exit /b 1
call :Compile ..\src\preview\backend.cppm backend.o       || exit /b 1
call :Compile ..\src\preview\live.cppm    live.o          || exit /b 1
call :Compile ..\src\app\render.cppm      render.o        || exit /b 1
call :Compile ..\src\main.cpp             main.o          || exit /b 1

echo [Link] build\%Output%
"%Compiler%" %LinkFlags% ^
    std.o core_text.o core_defaults.o core_gimbal.o core_audio.o core_script.o core_subtitle.o ^
    host_platform.o host_system.o host_project.o host_media.o ^
    backend.o live.o render.o main.o ^
    %Libraries% -o "%Output%" || exit /b 1

popd
echo [Done] Built build\%Output%
exit /b 0

:TryCompiler
if defined Compiler exit /b 0
for /f "tokens=1 delims=. " %%V in ('""%~1" -dumpversion 2^>nul"') do (
    if %%V GEQ 15 set "Compiler=%~1"
)
exit /b 0

:CheckVersion
set "_Maj="
for /f "tokens=1 delims=. " %%V in ('""%~1" -dumpversion 2^>nul"') do set "_Maj=%%V"
if not defined _Maj (
    echo [Error] Cannot run compiler: %~1
    exit /b 1
)
if %_Maj% LSS 15 (
    echo [Error] GCC 15+ required, found GCC %_Maj% at: %~1
    exit /b 1
)
exit /b 0

:Compile
echo [Compile] %~1
"%Compiler%" %Flags% -x c++ -c "%~1" -o "%~2"
exit /b %errorlevel%
