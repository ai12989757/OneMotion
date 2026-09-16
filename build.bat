@echo off
setlocal EnableExtensions
chcp 65001 >nul
cd /d "%~dp0"

set "CONFIG=%~1"
if not defined CONFIG set "CONFIG=Debug"

if /I not "%CONFIG%"=="Debug" if /I not "%CONFIG%"=="Release" if /I not "%CONFIG%"=="Asan" (
    echo Usage: build.bat [Debug^|Release^|Asan] [OneAnimData directory]
    exit /b 2
)

set "VCVARS="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" (
    for /f "usebackq delims=" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -find VC\Auxiliary\Build\vcvarsall.bat`) do if not defined VCVARS set "VCVARS=%%I"
)
if not defined VCVARS if exist "C:\Program Files\Microsoft Visual Studio\18\Insiders\VC\Auxiliary\Build\vcvarsall.bat" set "VCVARS=C:\Program Files\Microsoft Visual Studio\18\Insiders\VC\Auxiliary\Build\vcvarsall.bat"
if not defined VCVARS if exist "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvarsall.bat" set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvarsall.bat"
if not defined VCVARS if exist "C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvarsall.bat" set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvarsall.bat"
if not defined VCVARS if exist "C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvarsall.bat" set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvarsall.bat"
if not defined VCVARS if exist "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat"
if not defined VCVARS (
    echo Visual C++ build tools were not found.
    exit /b 1
)

call "%VCVARS%" x64 >nul
if errorlevel 1 exit /b 1

set "REPO_ROOT=%CD%"
set "BUILD_DIR=%REPO_ROOT%\build\%CONFIG%"
if not exist "%BUILD_DIR%" mkdir "%BUILD_DIR%"

set "FLAGS=/nologo /std:c++20 /EHsc /W4 /WX /permissive- /utf-8"
if /I "%CONFIG%"=="Release" set "FLAGS=%FLAGS% /O2 /DNDEBUG"
if /I "%CONFIG%"=="Asan" set "FLAGS=%FLAGS% /Od /Zi /DDEBUG /fsanitize=address"
if /I "%CONFIG%"=="Debug" set "FLAGS=%FLAGS% /Od /Zi /DDEBUG"

pushd "%BUILD_DIR%"
cl.exe %FLAGS% /I "%REPO_ROOT%\include" ^
    "%REPO_ROOT%\src\core.cpp" ^
    "%REPO_ROOT%\src\state_machine.cpp" ^
    "%REPO_ROOT%\src\animation.cpp" ^
    "%REPO_ROOT%\src\mixer.cpp" ^
    "%REPO_ROOT%\src\controller.cpp" ^
    "%REPO_ROOT%\tests\test_main.cpp" ^
    /Fe:one_motion_tests.exe /Fd:one_motion_tests.pdb
if errorlevel 1 (
    popd
    exit /b 1
)
one_motion_tests.exe
if errorlevel 1 (
    popd
    exit /b 1
)
popd

set "ONEANIMDATA_DIR=%~2"
if not defined ONEANIMDATA_DIR exit /b 0
for %%I in ("%ONEANIMDATA_DIR%") do set "ONEANIMDATA_DIR=%%~fI"
if not exist "%ONEANIMDATA_DIR%\one_anim_data.h" (
    echo one_anim_data.h was not found in "%ONEANIMDATA_DIR%".
    exit /b 1
)

pushd "%BUILD_DIR%"
cl.exe %FLAGS% /I "%REPO_ROOT%\include" /I "%ONEANIMDATA_DIR%" ^
    "%REPO_ROOT%\src\core.cpp" ^
    "%REPO_ROOT%\src\animation.cpp" ^
    "%REPO_ROOT%\src\anim_data_adapter.cpp" ^
    "%REPO_ROOT%\tests\test_anim_data_adapter.cpp" ^
    /Fe:one_motion_animdata_tests.exe /Fd:one_motion_animdata_tests.pdb
if errorlevel 1 (
    popd
    exit /b 1
)
one_motion_animdata_tests.exe
set "TEST_RESULT=%ERRORLEVEL%"
popd
exit /b %TEST_RESULT%
