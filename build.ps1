$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot
$bin = "$env:LOCALAPPDATA\NativeVideoEditor\toolchain\w64devkit\bin"
if (Test-Path "$bin\g++.exe") { $env:PATH = "$bin;$env:PATH" }
New-Item -ItemType Directory -Force build | Out-Null
& windres.exe Browser.rc -O coff -o build/resource.o
if ($LASTEXITCODE) { throw "Resource build failed" }
& dlltool.exe -d sqlite.def -l build/libsqlite.a
if ($LASTEXITCODE) { throw 'SQLite import library failed' }
& g++.exe main.cpp build/resource.o build/libsqlite.a -o build/Browser.exe -std=c++20 -O2 -Wall -Wextra -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -static -s -mwindows -municode -lpsapi -lshell32 -lole32 -luuid -lcomdlg32 -ldwmapi -lgdiplus -lgdi32 -lcomctl32
if ($LASTEXITCODE) { throw 'Build failed' }
