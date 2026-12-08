<#
.SYNOPSIS
  Compiles the shipped translation units with /W4 and fails on any warning C.

.DESCRIPTION
  The set is src\manager.c, src\host.c and every module under modules\ -
  the files the release is built from. The manager is a single translation
  unit of ~13.5k lines, and at /W3 the compiler stays quiet about exactly
  the classes of mistake that pile up in a file that size: an unused
  parameter left behind by a signature that lost its use, a local computed
  and never read, a name shadowing an outer one, a printf-style call whose
  varargs were not annotated. /W4 reports all of them, and the tree is
  kept at zero, so the next warning is news rather than noise.

  Each file is compiled the way build.ps1 ships it, plus /W4: the manager
  keeps the gate's original /TP mode (stricter than its C build, and its
  zero-warning state was earned under it), the host gets build.ps1's
  MinHook include paths, the modules get the SDK's.

  Only the compile is checked: no link, no resources, nothing written
  outside build\obj. The lab tools under tools\ are not in the set: they
  are evidence harnesses, not shipped code, and the ones that gate a
  release (fan_blob_check) carry their own compile line.

  A single file can still be checked on its own with -Source; the include
  paths follow the file the same way they do in the default set.

.USAGE
  powershell -ExecutionPolicy Bypass -File tools\check_w4.ps1
  powershell -ExecutionPolicy Bypass -File tools\check_w4.ps1 -Source src\host.c
#>
param(
    [string[]] $Source = @()
)
$ErrorActionPreference = 'Stop'
$root = Join-Path $PSScriptRoot '..'

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (!(Test-Path $vswhere)) { throw 'vswhere.exe not found - install the VC++ tools' }
$vsPath = & $vswhere -latest -products * `
    -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 `
    -property installationPath
if (-not $vsPath) { throw 'No Visual Studio installation with C++ tools found.' }
$vcvars = Join-Path $vsPath 'VC\Auxiliary\Build\vcvars64.bat'
if (!(Test-Path $vcvars)) { throw "vcvars64.bat not found: $vcvars" }

if (-not (Test-Path -LiteralPath (Join-Path $root 'build\obj'))) {
    New-Item -ItemType Directory -Force -Path (Join-Path $root 'build\obj') | Out-Null
}

if ($Source.Count -eq 0) {
    $Source = @('src\manager.c', 'src\host.c')
    $Source += @(Get-ChildItem -LiteralPath (Join-Path $root 'modules') -Recurse -Filter *.c |
        ForEach-Object { 'modules\' + $_.Directory.Name + '\' + $_.Name })
}

$total = 0
$failed = $false
foreach ($s in $Source) {
    # build.ps1's own flags per target: the manager needs no include path,
    # the host the MinHook headers, the modules the SDK. /TP stays the
    # manager's only - the mode its zero-warning state was earned under.
    $inc = ''
    $tp  = ''
    if ($s -eq 'src\manager.c') { $tp = ' /TP' }
    if ($s -eq 'src\host.c') {
        $inc = ' /I third_party\minhook\include /I third_party\minhook\src /I include'
    } elseif ($s -like 'modules\*') {
        $inc = ' /I include'
    }
    $log = Join-Path $env:TEMP ('exsm_w4_{0}.log' -f ($s -replace '[\\/]', '_'))
    $cl = 'cl /nologo /W4 /O2 /MT /GS /utf-8 /D_CRT_SECURE_NO_WARNINGS' + $tp +
          $inc + ' /c ' + ('"{0}" /Fobuild\obj\w4_check.obj' -f $s)
    $cmd = ('"{0}" >nul && cd /d "{1}" && {2}' -f $vcvars, $root, $cl)
    cmd /c $cmd 2>&1 | Out-File -Encoding utf8 $log

    $warns = @(Select-String -Path $log -Pattern 'warning C' | ForEach-Object { $_.Line.Trim() })
    foreach ($w in $warns) { $w }
    '{0}: {1} warning(s)' -f $s, $warns.Count
    if ($LASTEXITCODE -ne 0) {
        'compile failed - see ' + $log
        $failed = $true
    }
    $total += $warns.Count
}
if ($failed) { exit 1 }
exit [int][bool]$total