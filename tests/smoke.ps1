param([switch]$Stress)
$ErrorActionPreference='Stop'
Set-Location (Split-Path $PSScriptRoot)
& .\build.ps1 -TestBuild
$scenarios=@('--new','','--crash','','--private','--feature','--graphics','--permissions','--close-last','--restore-check','--workspace','--restore-layout','--persistence')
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
    $hostProcess=Start-Process -FilePath '.\build\test.exe' -WindowStyle Hidden -ArgumentList '--peer-host' -PassThru
    $client=Start-Process -FilePath '.\build\test.exe' -WindowStyle Hidden -ArgumentList '--peer-client' -PassThru
    if(!$client.WaitForExit(15000) -or !$hostProcess.WaitForExit(15000)){throw 'Peer test timed out'}
    if($client.ExitCode -or $hostProcess.ExitCode){throw "Peers failed $($client.ExitCode) / $($hostProcess.ExitCode)"}
    Write-Output 'Passed cross-window search and transfer'
} finally {
    Remove-Item -LiteralPath .\build\test.exe
}
