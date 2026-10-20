$ErrorActionPreference = 'Stop'
Get-CimInstance Win32_Process -Filter "Name='ssh.exe'" | Where-Object {
    $_.CommandLine -like '*127.0.0.1:8768:127.0.0.1:8080*' -and $_.CommandLine -like '*aicar-vm*'
} | ForEach-Object { Stop-Process -Id $_.ProcessId -ErrorAction SilentlyContinue }
Write-Host 'Official upper-computer tunnel closed. This does NOT stop the car or its program.'
