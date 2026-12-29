param([ValidateRange(5,86400)][int]$Seconds=3600)
$ErrorActionPreference='Stop'
Set-Location (Split-Path $PSScriptRoot)
& .\build.ps1 -TestBuild
$old=$env:BROWSER_TEST_ID
try {
    $env:BROWSER_TEST_ID=[guid]::NewGuid().ToString()
    foreach($scenario in '--runtime','--restore-runtime',"--soak=$Seconds"){
        $p=Start-Process -FilePath '.\build\test.exe' -WindowStyle Hidden -PassThru -ArgumentList $scenario
        $deadline=if($scenario -like '--soak=*'){$Seconds+30}else{30}
        if(!$p.WaitForExit($deadline*1000)){
            $p.Kill()
            throw "Timed out $scenario"
        }
        if($p.ExitCode){throw "$scenario failed with $($p.ExitCode)"}
        Write-Output "Passed $scenario"
    }
} finally {
    $env:BROWSER_TEST_ID=$old
}
