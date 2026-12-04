@echo off
setlocal

if not defined Compiler set "Compiler=D:\GCC\bin\g++.exe"
set "Flags=-O3 -std=c++23 -pthread -fmodules -DUNICODE -D_UNICODE"
set "Libraries=-static -lopengl32 -lgdi32 -lshell32 -lwinmm"
set "Output=bin\engine.exe"

if /i "%~1"=="clean" (
    if exist build rmdir /s /q build
    if exist gcm.cache rmdir /s /q gcm.cache
    if exist engine.exe del /f /q engine.exe
    echo [Clean] Done.
    exit /b 0
)

if not exist build\bin mkdir build\bin
pushd build || exit /b 1

if not exist gcm.cache\std.gcm (
    echo [Std] Compiling bits/std.cc...
    "%Compiler%" %Flags% -fsearch-include-path -c bits/std.cc -o std.o || exit /b 1
)

call :Compile ..\src\core\text.cppm      text.o     || exit /b 1
call :Compile ..\src\core\system.cppm    system.o   || exit /b 1
call :Compile ..\src\media\project.cppm  project.o  || exit /b 1
call :Compile ..\src\media\gimbal.cppm   gimbal.o   || exit /b 1
call :Compile ..\src\media\audio.cppm    audio.o    || exit /b 1
call :Compile ..\src\app\script.cppm     script.o   || exit /b 1
call :Compile ..\src\media\subtitle.cppm subtitle.o || exit /b 1
call :Compile ..\src\preview\live.cppm   live.o     || exit /b 1
call :Compile ..\src\app\render.cppm     render.o   || exit /b 1
call :Compile ..\src\main.cpp            main.o     || exit /b 1

echo [Link] build\%Output%
"%Compiler%" -O3 -pthread ^
    std.o text.o system.o ^
    project.o gimbal.o audio.o script.o ^
    subtitle.o live.o render.o main.o ^
    %Libraries% -o "%Output%" || exit /b 1

popd
echo [Done] Built build\%Output%
exit /b 0

:Compile
echo [Compile] %~1
"%Compiler%" %Flags% -x c++ -c "%~1" -o "%~2"
exit /b %errorlevel%