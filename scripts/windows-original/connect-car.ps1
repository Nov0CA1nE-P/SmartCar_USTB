param([string]$BoardIp='192.168.3.82')
$ErrorActionPreference='Stop'
$address=$null
if (-not [Net.IPAddress]::TryParse($BoardIp,[ref]$address) -or $address.AddressFamily -ne 'InterNetwork') { throw 'Invalid board IPv4' }
Write-Host 'Official program: steering follows the camera; motor starts STOPPED.'
Write-Host 'Keep motor power off for setup and leave room for the steering wheels.'
$script=@'
set -eu
file=/home/root/project-official-button-20261020
expected=cc0f5bbc7bb4ad36bd154fa14faa5ba6a0acd7cb6f88c879bf9133f7854e5347
# Motor-only testall does not necessarily own a camera. Check before reuse too.
for process in /proc/[0-9]*; do
    name=$(cat "$process/comm" 2>/dev/null || true)
    executable=$(readlink "$process/exe" 2>/dev/null || true)
    case "$name:$executable" in
        testall:*|*:*/testall|*:*/testall\ \(deleted\))
            echo "Motor testall is running (PID ${process##*/}). Nothing was started or stopped. Exit testall with motor power off before using the official program."
            exit 6
            ;;
    esac
done
[ -f "$file" ] || { echo 'Saved official binary is missing.'; exit 2; }
[ "$(sha256sum "$file" | cut -d' ' -f1)" = "$expected" ] || { echo 'Saved official binary changed; verify source and build first.'; exit 3; }
pid=''
if [ -f /home/root/official-control.pid ]; then pid=$(cat /home/root/official-control.pid); fi
case "$pid" in ''|*[!0-9]*) pid='' ;; esac
if [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null; then
    if [ "$(readlink /proc/$pid/exe)" = "$file" ]; then
        echo "Reusing official program PID $pid. No START was sent."
        exit 0
    fi
fi
owners=$(fuser /dev/video0 /dev/video1 2>/dev/null || true)
[ -z "$owners" ] || { echo "Camera occupied by another program: $owners. Nothing was stopped."; exit 4; }
cd /home/root
if [ -f official-control.log ]; then
    mkdir -p backups
    cp -p official-control.log "backups/official-control-before-$$.log"
fi
LD_LIBRARY_PATH="/home/root/lib:/home/root/opencv_loongxin/lib:/home/root:${LD_LIBRARY_PATH:-}" nohup "$file" >official-control.log 2>&1 </dev/null &
pid=$!
printf '%s\n' "$pid" >official-control.pid
sleep 2
kill -0 "$pid" || { tail -n 15 official-control.log; exit 5; }
echo "Official program started: PID $pid, default STOPPED. No START was sent."
'@
# Windows PowerShell 5.1 can strip embedded quotes in native command arguments.
# Send the shell source through stdin instead, preserving quotes and LF endings.
$sshInfo = New-Object System.Diagnostics.ProcessStartInfo
$sshInfo.FileName = (Get-Command ssh.exe -ErrorAction Stop).Source
$sshInfo.Arguments = "-T -o BatchMode=yes -o ConnectTimeout=5 root@$BoardIp sh -s"
$sshInfo.UseShellExecute = $false
$sshInfo.CreateNoWindow = $true
$sshInfo.RedirectStandardInput = $true
$sshProcess = [System.Diagnostics.Process]::Start($sshInfo)
try {
    $sshProcess.StandardInput.Write($script.Replace("`r`n","`n") + "`n")
    $sshProcess.StandardInput.Close()
    $sshProcess.WaitForExit()
    $exitCode = $sshProcess.ExitCode
} finally {
    $sshProcess.Dispose()
}
if ($exitCode -ne 0) { throw "Official car connection failed (exit $exitCode)." }
