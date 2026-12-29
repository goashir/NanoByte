$ErrorActionPreference='Stop'
Set-Location (Split-Path $PSScriptRoot)
$bin="$env:LOCALAPPDATA\NativeVideoEditor\toolchain\w64devkit\bin"
if(Test-Path "$bin\g++.exe"){ $env:PATH="$bin;$env:PATH" }
New-Item -ItemType Directory -Force build | Out-Null
& windres.exe Browser.rc -O coff -o build/resource.o
if($LASTEXITCODE){throw 'Resource build failed'}
& dlltool.exe -d sqlite.def -l build/libsqlite.a
if($LASTEXITCODE){throw 'SQLite import build failed'}
& g++.exe main.cpp build/resource.o build/libsqlite.a -o build/test.exe -std=c++20 -Wall -Wextra -DBROWSER_SMOKE_TEST -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -static -municode -lpsapi -lshell32 -lole32 -luuid -lcomdlg32 -ldwmapi -lgdiplus -lgdi32 -lcomctl32
if($LASTEXITCODE){throw 'Test build failed'}
$env:BROWSER_TEST_ID=[guid]::NewGuid().ToString()
foreach($scenario in '--new','','--crash','','--private','--feature'){
    $opts=@{FilePath='.\build\test.exe';WindowStyle='Hidden';PassThru=$true}
    if($scenario){$opts.ArgumentList=$scenario}
    $p=Start-Process @opts
    if(!$p.WaitForExit(12000)){throw "Timeout $scenario"}
    if($p.ExitCode){throw "Test $scenario failed with $($p.ExitCode)"}
    if(!$scenario){$scenario="recovery"}
    Write-Output "Passed $scenario"
}
Remove-Item -LiteralPath .\build\test.exe
