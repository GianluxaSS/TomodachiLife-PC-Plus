param(
    [ValidateSet('all', 'host', 'launcher')]
    [string]$Target = 'all'
)

$ErrorActionPreference = 'Stop'

$Repo = Split-Path -Parent $PSScriptRoot
$Deps = Join-Path $Repo 'deps'
$Work = Join-Path $Repo 'build\work'
$Py   = Join-Path $Deps 'python\python.exe'

if (-not (Test-Path $Py)) {
    throw "Private Python not found at $Py. Run scripts\bootstrap.ps1 -NoLaunch first."
}

function Build-Host {
    Write-Host '=== Staging runtime and building host (tomodachi_native.exe) ==='
    $t0 = Get-Date
    $vcvars = Find-VcVars64
    & $Py (Join-Path $Repo 'scripts\stage.py')
    if ($LASTEXITCODE -ne 0) {
        throw "stage.py failed with exit code $LASTEXITCODE"
    }

    $env:RECOMP_CLANG   = Join-Path $Deps 'llvm\bin\clang.exe'
    $env:SDL3_ROOT      = Join-Path $Deps 'SDL3'
    $env:VULKAN_HEADERS = Join-Path $Deps 'Vulkan-Headers'
    $env:IMGUI_ROOT     = Join-Path $Deps 'imgui'
    $env:FFMPEG_ROOT    = Join-Path $Deps 'ffmpeg'
    $env:SUYU_ROOT      = Join-Path $Deps 'suyu'

    $genPy = @'
import os, sys, subprocess
repo = sys.argv[1]
work = sys.argv[2]
sys.path.insert(0, os.path.join(repo, 'scripts'))
import setup
if not os.path.exists(os.path.join(work, 'quad_tests.h')):
    subprocess.run([sys.executable, 'gen_quad_tests.py'], cwd=work, check=True)
if not os.path.exists(os.path.join(work, 'sdktest_data.h')):
    subprocess.run([sys.executable, 'gen_sdktest.py'], cwd=work, check=True)
if not os.path.exists(os.path.join(work, 'sdklift_install.h')):
    with open(os.path.join(repo, 'tools', 'lifter', 'sdklift_roots.txt'), encoding='utf-8', errors='replace') as f:
        text = f.read()
    with open(os.path.join(work, 'sdklift_install.h'), 'w', newline='\n') as g:
        g.write(setup.install_header(text))
for name, var in (('fake_whitelist.h', 'audit_whitelist'), ('fake_openlist.h', 'audit_openlist')):
    p = os.path.join(work, name)
    if not os.path.exists(p):
        with open(p, 'w', newline='\n') as f:
            f.write(setup.STUB_LIST % var)
'@
    & $Py -c $genPy $Repo $Work
    if ($LASTEXITCODE -ne 0) {
        throw "Generating host headers failed with exit code $LASTEXITCODE"
    }

    $objDir = Join-Path $Work 'obj_host'
    New-Item -ItemType Directory -Force $objDir | Out-Null
    $cmdFile = Join-Path $objDir 'build_host.cmd'
    $cmdLines = @(
        '@echo off',
        "call `"$vcvars`" >nul",
        'if errorlevel 1 exit /b %errorlevel%',
        "pushd `"$Work`"",
        "`"$Py`" build.py host",
        'set RC=%errorlevel%',
        'popd',
        'exit /b %RC%'
    )
    Set-Content -Path $cmdFile -Value $cmdLines -Encoding ASCII

    & cmd.exe /c "`"$cmdFile`""
    $rc = $LASTEXITCODE
    if ($rc -ne 0) {
        throw "build.py host failed with exit code $rc"
    }

    $exe = Join-Path $Work 'tomodachi_native.exe'
    $sdl = Join-Path $Work 'SDL3.dll'
    if (-not (Test-Path $exe)) { throw "Expected output missing: $exe" }
    if (-not (Test-Path $sdl)) { throw "Expected output missing: $sdl" }

    $mb = [math]::Round((Get-Item $exe).Length / 1MB, 2)
    $dt = [math]::Round(((Get-Date) - $t0).TotalSeconds, 1)
    Write-Host "Host ready: $exe ($mb MB) in ${dt}s"
}

function Find-VcVars64 {
    $defaultPath = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
    if (Test-Path $defaultPath) {
        return $defaultPath
    }
    $vswhere = 'C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path $vswhere) {
        $installPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null
        if ($installPath) {
            $candidate = Join-Path $installPath.Trim() 'VC\Auxiliary\Build\vcvars64.bat'
            if (Test-Path $candidate) {
                return $candidate
            }
        }
    }
    throw 'Could not locate vcvars64.bat (Visual Studio Build Tools x64 C++ tools).'
}

function Build-Launcher {
    Write-Host '=== Building launcher (TomodachiLauncher.exe) ==='
    $t0 = Get-Date
    $vcvars = Find-VcVars64

    $verFile = Join-Path $Repo 'version.txt'
    $baseVer = if (Test-Path $verFile) { (Get-Content $verFile -Raw).Trim() } else { 'dev' }
    if (-not $baseVer) { $baseVer = 'dev' }
    $gitDesc = 'dev'
    try {
        $g = & git -C $Repo describe --always --dirty 2>$null
        if ($LASTEXITCODE -eq 0 -and $g) {
            $gitDesc = $g.Trim()
        }
    } catch {}
    $fullVer = "$baseVer ($gitDesc)"

    $objDir = Join-Path $Work 'obj_launcher'
    New-Item -ItemType Directory -Force $objDir | Out-Null

    $sdlInc = Join-Path $Deps 'SDL3\include'
    $sdlLib = Join-Path $Deps 'SDL3\lib\x64\SDL3.lib'
    $sdlDll = Join-Path $Deps 'SDL3\lib\x64\SDL3.dll'
    $incLauncher = Join-Path $Repo 'launcher'
    $incStb      = Join-Path $Repo 'third_party\stb'
    $srcLauncher = Join-Path $Repo 'launcher\launcher.cpp'
    $objLauncher = Join-Path $objDir 'launcher.obj'
    $outLauncher = Join-Path $Work 'TomodachiLauncher.exe'

    $cmdFile = Join-Path $objDir 'build_launcher.cmd'
    $cmdLines = @(
        '@echo off',
        "call `"$vcvars`" >nul",
        'if errorlevel 1 exit /b %errorlevel%',
        "cl.exe /nologo /std:c++17 /EHsc /O2 /W0 /utf-8 /D_CRT_SECURE_NO_WARNINGS /DLAUNCHER_VERSION=`"\`"$fullVer\`"`" /I`"$incLauncher`" /I`"$incStb`" /I`"$sdlInc`" /c `"$srcLauncher`" /Fo:`"$objLauncher`"",
        'if errorlevel 1 exit /b %errorlevel%',
        "link.exe /nologo /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup `"$objLauncher`" `"$sdlLib`" user32.lib shell32.lib ole32.lib gdi32.lib advapi32.lib urlmon.lib crypt32.lib iphlpapi.lib ws2_32.lib /OUT:`"$outLauncher`"",
        'if errorlevel 1 exit /b %errorlevel%'
    )
    Set-Content -Path $cmdFile -Value $cmdLines -Encoding ASCII

    & cmd.exe /c "`"$cmdFile`""
    if ($LASTEXITCODE -ne 0) {
        throw "Launcher build failed with exit code $LASTEXITCODE"
    }

    $workSdl = Join-Path $Work 'SDL3.dll'
    if (-not (Test-Path $workSdl) -and (Test-Path $sdlDll)) {
        Copy-Item $sdlDll $workSdl -Force
    }

    if (-not (Test-Path $outLauncher)) {
        throw "Expected output missing: $outLauncher"
    }

    $mb = [math]::Round((Get-Item $outLauncher).Length / 1MB, 2)
    $dt = [math]::Round(((Get-Date) - $t0).TotalSeconds, 1)
    Write-Host "Launcher ready: $outLauncher ($mb MB) in ${dt}s"
}

if ($Target -eq 'all' -or $Target -eq 'host') {
    Build-Host
}
if ($Target -eq 'all' -or $Target -eq 'launcher') {
    Build-Launcher
}
