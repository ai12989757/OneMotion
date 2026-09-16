[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release', 'Asan')]
    [string]$Configuration = 'Debug',

    [string]$OneAnimDataDir = ''
)

$ErrorActionPreference = 'Stop'
$repoRoot = $PSScriptRoot
$vsWhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vcVars = $null

if (Test-Path $vsWhere) {
    $vcVars = & $vsWhere -latest -products * `
        -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 `
        -find VC\Auxiliary\Build\vcvarsall.bat | Select-Object -First 1
}
if (-not $vcVars -and (Test-Path 'C:\Program Files\Microsoft Visual Studio\18\Insiders\VC\Auxiliary\Build\vcvarsall.bat')) {
    $vcVars = 'C:\Program Files\Microsoft Visual Studio\18\Insiders\VC\Auxiliary\Build\vcvarsall.bat'
}
if (-not $vcVars -and (Test-Path 'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvarsall.bat')) {
    $vcVars = 'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvarsall.bat'
}
if (-not $vcVars) { throw 'Visual C++ build tools were not found.' }

$buildDir = Join-Path $repoRoot "build\$Configuration"
New-Item -ItemType Directory -Path $buildDir -Force | Out-Null
$flags = '/nologo /std:c++20 /EHsc /W4 /WX /permissive- /utf-8'
if ($Configuration -eq 'Release') { $flags += ' /O2 /DNDEBUG' }
elseif ($Configuration -eq 'Asan') { $flags += ' /Od /Zi /DDEBUG /fsanitize=address' }
else { $flags += ' /Od /Zi /DDEBUG' }

$sources = @(
    'src\core.cpp',
    'src\state_machine.cpp',
    'src\animation.cpp',
    'src\mixer.cpp',
    'src\controller.cpp',
    'tests\test_main.cpp'
) | ForEach-Object { Join-Path $repoRoot $_ }

$resolvedAnimData = ''
if ($OneAnimDataDir) {
    $resolvedAnimData = [System.IO.Path]::GetFullPath($OneAnimDataDir)
    if (-not (Test-Path (Join-Path $resolvedAnimData 'one_anim_data.h'))) {
        throw "one_anim_data.h was not found in $resolvedAnimData"
    }
}

$sourceArguments = ($sources | ForEach-Object { "`"$_`"" }) -join ' '
$command = "pushd `"$buildDir`" && call `"$vcVars`" x64 >nul && cl.exe $flags /I`"$repoRoot\include`" $sourceArguments /Fe:one_motion_tests.exe && one_motion_tests.exe"
cmd.exe /d /s /c $command
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

if ($resolvedAnimData) {
    $adapterSources = @(
        'src\core.cpp',
        'src\animation.cpp',
        'src\anim_data_adapter.cpp',
        'tests\test_anim_data_adapter.cpp'
    ) | ForEach-Object { "`"$(Join-Path $repoRoot $_)`"" }
    $adapterSourceArguments = $adapterSources -join ' '
    $adapterCommand = "pushd `"$buildDir`" && call `"$vcVars`" x64 >nul && cl.exe $flags /I`"$repoRoot\include`" /I`"$resolvedAnimData`" $adapterSourceArguments /Fe:one_motion_animdata_tests.exe && one_motion_animdata_tests.exe"
    cmd.exe /d /s /c $adapterCommand
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

exit 0
