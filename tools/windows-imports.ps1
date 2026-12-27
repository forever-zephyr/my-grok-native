$ErrorActionPreference = 'Stop'
$reader = Join-Path $env:LLVM_MINGW_ROOT 'bin\llvm-readobj.exe'
$report = & $reader --coff-imports build/MyGrok.exe
if ($LASTEXITCODE -ne 0) { throw 'Unable to inspect PE imports' }
$dlls = $report | ForEach-Object {
    if ($_ -match '^\s*Name:\s+([^\s]+\.dll)\s*$') { $Matches[1].ToLowerInvariant() }
} | Sort-Object -Unique
if (-not ($dlls -contains 'kernel32.dll')) { throw 'Missing Windows import table' }
$dlls | Tee-Object -FilePath package/windows-imports.txt
foreach ($dll in $dlls) {
    if ($dll -notmatch '^(api-ms-win-[a-z0-9-]+|ucrtbase|advapi32|bcrypt|comctl32|comdlg32|crypt32|gdi32|iphlpapi|kernel32|msvcrt|ncrypt|normaliz|ntdll|ole32|oleaut32|rpcrt4|secur32|shell32|shlwapi|user32|userenv|version|winmm|ws2_32|wldap32)\.dll$') {
        throw "Unreviewed runtime DLL: $dll"
    }
}
