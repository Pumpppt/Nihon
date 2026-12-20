@echo off
setlocal

if "%ANDROID_HOME%"=="" (
    if exist "%LOCALAPPDATA%\Android\Sdk" (
        set "ANDROID_HOME=%LOCALAPPDATA%\Android\Sdk"
    ) else (
        echo ANDROID_HOME is not set and default SDK path was not found.
        exit /b 1
    )
)

set "NDK_PATH="
if not "%ANDROID_NDK_HOME%"=="" (
    if exist "%ANDROID_NDK_HOME%\ndk-build.cmd" set "NDK_PATH=%ANDROID_NDK_HOME%"
)

if "%NDK_PATH%"=="" (
    for /d %%d in ("%ANDROID_HOME%\ndk\*") do (
        if exist "%%d\ndk-build.cmd" set "NDK_PATH=%%d"
    )
)

if "%NDK_PATH%"=="" (
    echo NDK not found under %ANDROID_HOME%\ndk
    exit /b 1
)

echo Using NDK: %NDK_PATH%
set "BUILD_DIR=%CD%\build"
if not exist "%BUILD_DIR%" mkdir "%BUILD_DIR%"

call "%NDK_PATH%\ndk-build.cmd" ^
  NDK_PROJECT_PATH=. ^
  APP_BUILD_SCRIPT=Android.mk ^
  NDK_APPLICATION_MK=Application.mk ^
  NDK_OUT="%BUILD_DIR%" ^
  NDK_LIBS_OUT="%CD%\libs" ^
  -j%NUMBER_OF_PROCESSORS%

if errorlevel 1 (
    echo Build failed!
    exit /b 1
)

echo Build complete: %CD%\libs\arm64-v8a\libnihon.so
