param([string]$ComputerIp = '192.168.3.93')
$ErrorActionPreference = 'Stop'
$parsedAddress = $null
if (-not [System.Net.IPAddress]::TryParse($ComputerIp, [ref]$parsedAddress) -or
    $parsedAddress.AddressFamily -ne [System.Net.Sockets.AddressFamily]::InterNetwork) {
    throw 'Invalid computer IPv4.'
}
if (-not (Get-NetIPAddress -AddressFamily IPv4 | Where-Object IPAddress -eq $ComputerIp)) {
    throw 'Computer Wi-Fi IP changed. Supply the current address with -ComputerIp.'
}

$sshPath = (Get-Command ssh -ErrorAction Stop).Source
$forwardSpecs = @(
    "${ComputerIp}:3000:127.0.0.1:3000",
    '127.0.0.1:3001:127.0.0.1:3001',
    '127.0.0.1:8768:127.0.0.1:8080'
)
$listeners = @(Get-NetTCPConnection -State Listen -ErrorAction SilentlyContinue |
    Where-Object LocalPort -in 3000,3001,8768)
$existingTunnel = $null
if ($listeners.Count -gt 0) {
    $candidates = @(Get-CimInstance Win32_Process -Filter "Name='ssh.exe'" |
        Where-Object {
            $_.CommandLine -like '*aicar-vm*' -and
            $_.CommandLine -like "*$($forwardSpecs[0])*" -and
            $_.CommandLine -like "*$($forwardSpecs[1])*" -and
            $_.CommandLine -like "*$($forwardSpecs[2])*"
        })
    foreach ($candidate in $candidates) {
        $ownedListeners = @($listeners | Where-Object OwningProcess -eq $candidate.ProcessId)
        if ($ownedListeners.Count -eq 3 -and $listeners.Count -eq 3 -and
            @($ownedListeners.LocalPort | Sort-Object -Unique).Count -eq 3) {
            $existingTunnel = $candidate
            break
        }
    }
    if (-not $existingTunnel) {
        $occupied = ($listeners | ForEach-Object { "$($_.LocalPort) (PID $($_.OwningProcess))" }) -join ', '
        throw "Required ports are occupied or this tool has an incomplete tunnel: $occupied. Use this folder's stop.cmd for its own tunnel, or inspect the other listener."
    }
}

$backend = @'
cd /home/smartcar/codex-build/official-upper || exit 2
if ! ss -ltn | grep -q ':3001 '; then
    nohup /home/smartcar/.nvm/versions/node/v22.20.0/bin/node run.js >/home/smartcar/codex-build/official-upper.log 2>&1 </dev/null &
    sleep 1
fi
for port in 3000 3001 8080; do
    ss -ltn | grep -q ":${port} " || { echo "VM port $port is not listening"; tail -n 8 /home/smartcar/codex-build/official-upper.log; exit 3; }
done
'@
# Windows PowerShell passes CRLF through SSH; the remote shell needs LF.
$backend = $backend.Replace("`r`n", "`n")
& $sshPath -o BatchMode=yes -o ConnectTimeout=5 aicar-vm $backend
if ($LASTEXITCODE -ne 0) { throw 'VM backend is not ready. Check that the VM is running and aicar-vm is reachable.' }

$taskTunnel = $null
try {
    if ($existingTunnel) {
        Write-Host "Reusing upper-computer tunnel (PID $($existingTunnel.ProcessId))."
    } else {
        $taskTunnel = Start-Process -FilePath $sshPath -WindowStyle Hidden -PassThru -RedirectStandardError (Join-Path $PSScriptRoot 'tunnel.stderr.log') -ArgumentList @(
            '-N','-L',$forwardSpecs[0],'-L',$forwardSpecs[1],'-L',$forwardSpecs[2],
            '-o','ExitOnForwardFailure=yes','-o','BatchMode=yes','-o','ConnectTimeout=5',
            '-o','ServerAliveInterval=15','-o','ServerAliveCountMax=3','aicar-vm'
        )
    }

    $webReady = $false
    for ($attempt = 0; $attempt -lt 5; $attempt++) {
        if ($taskTunnel) {
            $taskTunnel.Refresh()
            if ($taskTunnel.HasExited) { throw 'Upper-computer SSH forwarding failed. See tunnel.stderr.log in this folder.' }
        }
        $response = $null
        try {
            $request = [System.Net.HttpWebRequest]::Create('http://127.0.0.1:8768/')
            $request.Proxy = $null
            $request.Timeout = 3000
            $response = $request.GetResponse()
            $webReady = ([int]$response.StatusCode -eq 200)
        } catch {
            $webReady = $false
        } finally {
            if ($response) { $response.Close() }
        }
        if ($webReady) { break }
        Start-Sleep -Milliseconds 500
    }
    if (-not $webReady) { throw 'The official web page is not responding. Check VM service ports 3000, 3001 and 8080.' }
} catch {
    if ($taskTunnel) {
        $taskTunnel.Refresh()
        if (-not $taskTunnel.HasExited) { Stop-Process -Id $taskTunnel.Id -ErrorAction SilentlyContinue }
    }
    throw
}

Write-Host 'Official web ready: http://127.0.0.1:8768/'
Write-Host "Board must connect to ${ComputerIp}:3000. This script does not launch the car program."
