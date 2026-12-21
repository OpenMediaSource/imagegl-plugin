@echo off
setlocal EnableExtensions DisableDelayedExpansion

set "ARCH=both"
set "LICENSE_EXPIRES="
for %%I in ("%~dp0..") do set "ROOT=%%~fI"
goto :parse_args

:usage
echo Usage: scripts\build_windows.cmd [options]
echo.
echo Build imagegl-plugin Windows release bundles with Visual Studio 2022:
echo   x64    produce build-win-x64\dist\imagegl-plugin-win-x64-*.zip
echo   arm64  cross-compile build-win-arm64\dist\imagegl-plugin-win-arm64-*.zip
echo.
echo Options:
echo   -Arch x64^|arm64^|both       Target architecture ^(default: both^)
echo   -LicenseExpires YYYY-MM-DD  Sign a term license expiring on that date
echo   -h, --help                 Show this help
exit /b 0

:usage_error
echo Run "scripts\build_windows.cmd --help" for usage. 1>&2
exit /b 2

:parse_args
if "%~1"=="" goto :args_done
if /i "%~1"=="-Arch" goto :parse_arch
if /i "%~1"=="-LicenseExpires" goto :parse_license_expires
if /i "%~1"=="-h" goto :usage
if /i "%~1"=="--help" goto :usage
if "%~1"=="/?" goto :usage
echo error: unknown argument: %~1 1>&2
goto :usage_error

:parse_arch
if "%~2"=="" (
    echo error: missing value for -Arch 1>&2
    goto :usage_error
)
set "ARCH=%~2"
shift
shift
goto :parse_args

:parse_license_expires
if "%~2"=="" (
    echo error: missing value for -LicenseExpires 1>&2
    goto :usage_error
)
set "LICENSE_EXPIRES=%~2"
shift
shift
goto :parse_args

:args_done
if /i "%ARCH%"=="x64" goto :arch_valid
if /i "%ARCH%"=="arm64" goto :arch_valid
if /i "%ARCH%"=="both" goto :arch_valid
echo error: invalid -Arch value: %ARCH%; expected x64, arm64 or both 1>&2
goto :usage_error

:arch_valid
set "ROOT_FWD=%ROOT:\=/%"
set "LICCHK=%ROOT_FWD%/out/licchk.exe"
set "LICCHK_BUILD_DIR=%ROOT%\build-licchk"

where git >nul 2>nul
if errorlevel 1 goto :git_checked
git -C "%ROOT%" rev-parse --git-dir >nul 2>nul
if errorlevel 1 goto :git_checked
git -C "%ROOT%" submodule status --recursive 2>nul | findstr /b /c:"-" >nul
if not errorlevel 1 (
    echo error: uninitialized submodules detected. Run: git submodule update --init --recursive 1>&2
    exit /b 1
)
:git_checked

if /i "%ARCH%"=="x64" goto :build_x64
if /i "%ARCH%"=="arm64" goto :build_arm64
goto :build_both

:build_x64
call :build_one x64
if errorlevel 1 goto :build_failed
exit /b 0

:build_arm64
call :build_one arm64
if errorlevel 1 goto :build_failed
exit /b 0

:build_both
call :build_one x64
if errorlevel 1 goto :build_failed
call :build_one arm64
if errorlevel 1 goto :build_failed
exit /b 0

:build_failed
set "BUILD_RC=%ERRORLEVEL%"
exit /b %BUILD_RC%

:build_one
set "TARGET_ARCH=%~1"
if /i "%TARGET_ARCH%"=="x64" (
    set "PLATFORM=x64"
    set "BUNDLE_ARCH=win-x64"
) else (
    set "PLATFORM=ARM64"
    set "BUNDLE_ARCH=win-arm64"
)
set "BUILD_DIR=%ROOT%\build-%BUNDLE_ARCH%"
set "BUILD_DIR_FWD=%BUILD_DIR:\=/%"
set "LICCHK_SOURCE=%ROOT_FWD%/third_party/licchk/licchk.c"
set "LICCHK_INCLUDE_DIR=%BUILD_DIR_FWD%/licchk"
set "LICCHK_OUTPUT_DIR=%ROOT_FWD%/out"
set "LICENSE_EXPIRES_ARG="
if defined LICENSE_EXPIRES set "LICENSE_EXPIRES_ARG=-DIMAGEGL_LICENSE_EXPIRES=%LICENSE_EXPIRES%"

call :run_cmake -S "%ROOT%" -B "%BUILD_DIR%" -G "Visual Studio 17 2022" -A "%PLATFORM%" "-DIMAGEGL_LICCHK_EXE=%LICCHK%" %LICENSE_EXPIRES_ARG%
if errorlevel 1 exit /b %ERRORLEVEL%

rem The generated header uses the plugin public key; the signing CLI has to
rem compile against that header before the plugin POST_BUILD step signs.
call :run_cmake --build "%BUILD_DIR%" --config Release --target licchk_header
if errorlevel 1 exit /b %ERRORLEVEL%

rem Host x64 CLI even for the ARM64 cross build: signing runs on this machine.
call :run_cmake -S "%ROOT%\cmake\licchk_cli" -B "%LICCHK_BUILD_DIR%" -G "Visual Studio 17 2022" -A x64 "-DLICCHK_SOURCE=%LICCHK_SOURCE%" "-DLICCHK_INCLUDE_DIR=%LICCHK_INCLUDE_DIR%" "-DLICCHK_OUTPUT_DIR=%LICCHK_OUTPUT_DIR%"
if errorlevel 1 exit /b %ERRORLEVEL%
call :run_cmake --build "%LICCHK_BUILD_DIR%" --config Release --parallel
if errorlevel 1 exit /b %ERRORLEVEL%
if not exist "%ROOT%\out\licchk.exe" goto :licchk_missing
goto :licchk_ready

:licchk_missing
echo error: licchk CLI was not produced at "%LICCHK%" 1>&2
exit /b 1

:licchk_ready
call :run_cmake --build "%BUILD_DIR%" --config Release --target package_imagegl_plugin --parallel
if errorlevel 1 exit /b %ERRORLEVEL%

for %%F in ("%BUILD_DIR%\dist\imagegl-plugin-*.zip") do echo package: %%~fF
exit /b 0

:run_cmake
echo ==^> cmake %*
cmake %*
if errorlevel 1 goto :cmake_failed
exit /b 0

:cmake_failed
set "CMAKE_RC=%ERRORLEVEL%"
echo error: cmake failed with exit code %CMAKE_RC% 1>&2
exit /b %CMAKE_RC%
