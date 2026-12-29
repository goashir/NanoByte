$ErrorActionPreference='Stop'
Set-Location (Split-Path $PSScriptRoot)
$bin="$env:LOCALAPPDATA\NativeVideoEditor\toolchain\w64devkit\bin"
if(Test-Path "$bin\g++.exe"){ $env:PATH="$bin;$env:PATH" }
New-Item -ItemType Directory -Force build | Out-Null
& g++.exe tests/render_probe.cpp -o build/render_probe.exe -std=c++20 -O2 -Wall -Wextra -DUNICODE -D_UNICODE -static -s -ld2d1 -ldwrite -lgdi32
if($LASTEXITCODE){throw 'Probe build failed'}
try {
    & .\build\render_probe.exe
    if($LASTEXITCODE){throw "Probe failed with $LASTEXITCODE"}
} finally {
    Remove-Item -LiteralPath .\build\render_probe.exe
}
