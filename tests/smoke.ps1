param([switch]$Stress)
$ErrorActionPreference='Stop'
Set-Location (Split-Path $PSScriptRoot)
& .\build.ps1 -TestBuild
$scenarios=@('--new','','--crash','','--private','--feature','--graphics','--close-last','--restore-check')
if($Stress){$scenarios+='--stress'}
$env:BROWSER_TEST_ID=[guid]::NewGuid().ToString()
try {
    foreach($scenario in $scenarios){
        $opts=@{FilePath='.\build\test.exe';WindowStyle='Hidden';PassThru=$true}
        if($scenario){$opts.ArgumentList=$scenario}
        $p=Start-Process @opts
        if(!$p.WaitForExit(120000)){throw "Timeout $scenario"}
        if($p.ExitCode){throw "Test $scenario failed with $($p.ExitCode)"}
        if(!$scenario){$scenario='recovery'}
        Write-Output "Passed $scenario"
    }
} finally {
    Remove-Item -LiteralPath .\build\test.exe
}
