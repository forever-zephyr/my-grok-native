$ErrorActionPreference = 'Stop'
$clock = [Diagnostics.Stopwatch]::StartNew()
$client = Start-Process -FilePath package/MyGrok.exe -PassThru
try {
    do {
        Start-Sleep -Milliseconds 50
        $client.Refresh()
        if ($client.HasExited -or $clock.Elapsed.TotalSeconds -gt 20) { throw 'Main window did not start' }
    } until ($client.MainWindowHandle -ne 0)
    $elapsed = $clock.ElapsedMilliseconds
    $expected = 'My Grok Native v' + (Get-Content VERSION -Raw).Trim()
    if ($client.MainWindowTitle -ne $expected) { throw 'Unexpected title' }
    Start-Sleep -Seconds 1
    $client.Refresh()
    $initial = $client.TotalProcessorTime
    Start-Sleep -Seconds 2
    $client.Refresh()
    $idle = ($client.TotalProcessorTime - $initial).TotalMilliseconds
    $message = "Windows window ready $elapsed ms, working set $([int]($client.WorkingSet64/1024)) KiB, idle CPU $idle ms over 2s"
    $message | Tee-Object -FilePath $env:GITHUB_STEP_SUMMARY -Append
} finally {
    if (-not $client.HasExited) {
        $null = $client.CloseMainWindow()
        if (-not $client.WaitForExit(5000)) { $client.Kill(); throw 'Window did not close cleanly' }
    }
}
