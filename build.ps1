param([switch]$TestBuild)
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot
$bin = "$env:LOCALAPPDATA\NativeVideoEditor\toolchain\w64devkit\bin"
if (Test-Path "$bin\g++.exe") { $env:PATH = "$bin;$env:PATH" }
& "$PSScriptRoot/build-network.ps1"
$mode = if ($TestBuild) { 'test' } else { 'release' }
foreach ($folder in 'src/ui','src/storage','src/engine') {
    New-Item -ItemType Directory -Force "build/$mode/$folder" | Out-Null
}
& mingw32-make.exe -j4 "MODE=$mode"
if ($LASTEXITCODE) { throw 'Build failed' }
