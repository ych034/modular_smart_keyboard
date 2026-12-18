$ErrorActionPreference = 'Stop'
$dir = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $dir

# Locate protocol_core.c either alongside this script or in ../../firmware/common
$commonDir = $dir
if (-not (Test-Path (Join-Path $commonDir 'protocol_core.c'))) {
    $repoCommon = [System.IO.Path]::GetFullPath((Join-Path $dir '..\..\firmware\common'))
    if (Test-Path (Join-Path $repoCommon 'protocol_core.c')) {
        $commonDir = $repoCommon
    } else {
        throw "Could not find protocol_core.c in $dir or $repoCommon"
    }
}

$coreSrc = Join-Path $commonDir 'protocol_core.c'
$testSrc = Join-Path $dir 'sil_test_main.c'

function Invoke-CleanObj {
    Remove-Item -Path (Join-Path $dir '*.obj'), (Join-Path $dir '*.o') -ErrorAction SilentlyContinue
}

$gcc = Get-Command gcc -ErrorAction SilentlyContinue
if ($gcc) {
    Write-Host "Compiling with gcc ($($gcc.Source))..."
    & $gcc.Source -std=c11 -Wall -Wextra -Werror -O2 "-I$commonDir" $coreSrc $testSrc -o sil_test.exe
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    Invoke-CleanObj
    & (Join-Path $dir 'sil_test.exe')
    exit $LASTEXITCODE
}

$clang = Get-Command clang -ErrorAction SilentlyContinue
if ($clang) {
    Write-Host "Compiling with clang ($($clang.Source))..."
    & $clang.Source -std=c11 -Wall -Wextra -Werror -O2 "-I$commonDir" $coreSrc $testSrc -o sil_test.exe
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    Invoke-CleanObj
    & (Join-Path $dir 'sil_test.exe')
    exit $LASTEXITCODE
}

$vsCandidates = @(
    'C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvarsall.bat',
    'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvarsall.bat',
    'C:\Program Files\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat',
    'C:\Program Files (x86)\Microsoft Visual Studio\2019\Community\VC\Auxiliary\Build\vcvarsall.bat'
)
$vcvarsall = $vsCandidates | Where-Object { Test-Path $_ } | Select-Object -First 1
if ($vcvarsall) {
    Write-Host "Compiling with MSVC ($vcvarsall)..."
    $cmdLine = "`"$vcvarsall`" x64 && cl /nologo /std:c11 /W4 /WX /O2 /I`"$commonDir`" `"$coreSrc`" `"$testSrc`" /Fe:sil_test.exe"
    cmd.exe /c $cmdLine
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    Invoke-CleanObj
    & (Join-Path $dir 'sil_test.exe')
    exit $LASTEXITCODE
}

Write-Host "ERROR: No host C compiler (gcc / clang / MSVC) found." -ForegroundColor Red
exit 2
