param([switch]$TestBuild)
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot
$bin = "$env:LOCALAPPDATA\NativeVideoEditor\toolchain\w64devkit\bin"
if (Test-Path "$bin\g++.exe") { $env:PATH = "$bin;$env:PATH" }
& "$PSScriptRoot/build-network.ps1"
$quic = "$PSScriptRoot/build/deps/quic"
New-Item -ItemType Directory -Force $quic | Out-Null
$headers = @{
    'msquic.h' = 'c9abfdd02c45910649dd335d6bd82718e4ddd2fdb35fe550567c78f032551e0c'
    'msquic_winuser.h' = '7c54aea27c784bd9f2f609668f7141e299f0e35209015bd559a5ba12aa136d08'
}
foreach ($header in $headers.Keys) {
    $file = "$quic/$header"
    if (!(Test-Path $file) -or (Get-FileHash $file).Hash -ne $headers[$header]) {
        & curl.exe -fsSL --proto '=https' --retry 2 -o $file "https://raw.githubusercontent.com/microsoft/msquic/v2.5.5/src/inc/$header"
        if ($LASTEXITCODE -or (Get-FileHash $file).Hash -ne $headers[$header]) { throw "Cannot verify $header" }
    }
}
if ($TestBuild) {
    $qjs = "$PSScriptRoot/build/deps/qjs.tar.gz"
    $digest = '28BCD89AA3683FD2A946537E5CE3F11CC46B5CBF3383C7561AAEF3DF5FF9F1DD'
    if (!(Test-Path $qjs) -or (Get-FileHash $qjs).Hash -ne $digest) {
        & curl.exe -fsSL --proto '=https' --retry 2 -o $qjs https://codeload.github.com/quickjs-ng/quickjs/tar.gz/refs/tags/v0.18.0
        if ($LASTEXITCODE -or (Get-FileHash $qjs).Hash -ne $digest) { throw 'Cannot verify QuickJS-NG' }
    }
    $stamp = "$PSScriptRoot/build/deps/quickjs-0.18.0/.verified-$digest"
    if (!(Test-Path $stamp)) {
        & tar.exe -xf $qjs -C "$PSScriptRoot/build/deps"
        if ($LASTEXITCODE) { throw 'Cannot unpack QuickJS-NG' }
        New-Item -ItemType File -Path $stamp | Out-Null
    }
}
$mode = if ($TestBuild) { 'test' } else { 'release' }
foreach ($folder in 'src/ui','src/storage','src/engine') {
    New-Item -ItemType Directory -Force "build/$mode/$folder" | Out-Null
}
if ($TestBuild) { New-Item -ItemType Directory -Force "build/test/tests" | Out-Null }
& mingw32-make.exe -j4 "MODE=$mode"
if ($LASTEXITCODE) { throw 'Build failed' }
