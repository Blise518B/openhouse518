@echo off
setlocal
rem openhouse518: native Windows build (MSVC + vcpkg) of the overlay, at below-normal priority so it
rem can run while SteamVR is in use.
rem   build-518.bat            configure if needed, build openhouse-overlay, assemble dist\openhouse518
rem   build-518.bat all        the same, and every other target (driver, tools) built too
rem   build-518.bat configure  (re)configure only
rem   build-518.bat test       build and run the fork's own tests (the outline recorder, the plan in VR, the tracking record)
rem Needs Visual Studio 2022 Build Tools (C++ workload), vcpkg in C:\vcpkg (or set LH_VCPKG_ROOT) and
rem the OpenVR headers (ValveSoftware/openvr, headers\) in build-deps\openvr\headers.
rem The AVX2 triplet runs only on CPUs with AVX2: this is a build for this PC, not one to hand around.
rem Nothing here touches SteamVR: registering the overlay is `openhouse-overlay.exe --register`.
if defined LH_BUILD_LOW goto main
set LH_BUILD_LOW=1
start "" /belownormal /b /wait cmd /c ""%~f0" %*"
exit /b %errorlevel%

:main
pushd "%~dp0" || exit /b 1
if not defined LH_VCPKG_ROOT set "LH_VCPKG_ROOT=C:\vcpkg"
if not defined LH_BUILD_JOBS set LH_BUILD_JOBS=8
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || (echo vcvars64.bat failed & exit /b 1)
rem The VS environment points VCPKG_ROOT at its bundled copy; use the dedicated checkout.
set "VCPKG_ROOT=%LH_VCPKG_ROOT%"
set VCPKG_DISABLE_METRICS=1
set "STEP=%~1"
if "%STEP%"=="" set STEP=overlay
if not exist "build-deps\openvr\headers\openvr.h" (echo OpenVR headers missing: build-deps\openvr\headers\openvr.h & exit /b 1)
if "%STEP%"=="configure" goto configure
if not "%STEP%"=="overlay" if not "%STEP%"=="all" if not "%STEP%"=="test" (echo Unknown step "%STEP%" & exit /b 2)
if exist "build-msvc\build.ninja" goto build

:configure
rem Explicit cl: Strawberry Perl's gcc is on PATH and CMake could pick it.
cmake -S . -B build-msvc -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl ^
  "-DCMAKE_TOOLCHAIN_FILE=%LH_VCPKG_ROOT%\scripts\buildsystems\vcpkg.cmake" ^
  "-DVCPKG_OVERLAY_TRIPLETS=%CD%\triplets" -DVCPKG_TARGET_TRIPLET=x64-windows-static-avx2 ^
  "-DVCPKG_MANIFEST_FEATURES=viewer" "-DOPENVR_INCLUDE_DIR=%CD%\build-deps\openvr\headers" ^
  -DLH_BUILD_TESTS=OFF -DLH_BUILD_ORACLE_TESTS=OFF || exit /b 1
if "%STEP%"=="configure" exit /b 0

:build
if "%STEP%"=="test" goto test
if "%STEP%"=="all" (
  cmake --build build-msvc -- -j %LH_BUILD_JOBS% || exit /b 1
) else (
  cmake --build build-msvc --target openhouse-overlay -- -j %LH_BUILD_JOBS% || exit /b 1
)

set "OUT=dist\openhouse518"
if not exist "%OUT%" mkdir "%OUT%" || exit /b 1
rem A running overlay keeps its exe open, but Windows lets a running exe be renamed: it goes aside as
rem openhouse-overlay.old.exe and keeps running, the new build takes its name, and the next start (SteamVR's, or
rem the desktop window from the tray) is the new build.
if exist "%OUT%\openhouse-overlay.old.exe" del "%OUT%\openhouse-overlay.old.exe" >nul 2>nul
if exist "%OUT%\openhouse-overlay.new.exe" del "%OUT%\openhouse-overlay.new.exe" >nul 2>nul
copy /y "build-msvc\openhouse-overlay.exe" "%OUT%\openhouse-overlay.exe" >nul 2>nul
if not errorlevel 1 goto copied
ren "%OUT%\openhouse-overlay.exe" openhouse-overlay.old.exe
if errorlevel 1 (echo openhouse-overlay.exe is running and can't be moved aside: close it and build again & exit /b 1)
copy /y "build-msvc\openhouse-overlay.exe" "%OUT%\openhouse-overlay.exe" >nul || exit /b 1
echo openhouse-overlay.exe is running: it goes on as the build before; the next start is the new one
:copied
copy /y "LICENSE" "%OUT%\LICENSE.txt" >nul
for /f "delims=" %%c in ('git rev-parse --short HEAD') do set "COMMIT=%%c"
for /f "delims=" %%b in ('git rev-parse --abbrev-ref HEAD') do set "BRANCH=%%b"
> "%OUT%\BUILD.txt" (
  echo branch: %BRANCH%
  echo commit: %COMMIT%
  echo built:  %DATE% %TIME%
  echo with:   MSVC, vcpkg triplet x64-windows-static-avx2
)
echo Built: %CD%\%OUT%
exit /b 0

:test
rem Each on a line of its own with its errorlevel looked at: inside a ( ) block a failing step still left 0.
cmake --build build-msvc --target openhouse518-outline-test openhouse518-scene-test openhouse518-track-test openhouse518-body-test -- -j %LH_BUILD_JOBS%
if errorlevel 1 exit /b 1
build-msvc\openhouse518-outline-test.exe
if errorlevel 1 exit /b 1
build-msvc\openhouse518-scene-test.exe
if errorlevel 1 exit /b 1
build-msvc\openhouse518-track-test.exe
if errorlevel 1 exit /b 1
build-msvc\openhouse518-body-test.exe
if errorlevel 1 exit /b 1
exit /b 0
