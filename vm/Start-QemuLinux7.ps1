param(
    [string]$Manifest = (Join-Path $PSScriptRoot 'linux7-ready.json'),
    [string]$QemuDirectory = 'C:\Program Files\qemu'
)
$ErrorActionPreference = 'Stop'
$settings = Get-Content -LiteralPath $Manifest -Raw -Encoding UTF8 | ConvertFrom-Json
if ($settings.status -ne 'prepared' -or $settings.kernel_release -notmatch '^7\.0(?:\.0)?-sbpipe$') {
    throw 'Manifest is not a completed Linux 7.0 preparation.'
}
$kernelPath = (Resolve-Path -LiteralPath $settings.kernel).Path
$diskPath = (Resolve-Path -LiteralPath $settings.disk).Path
$kernelHash = (Get-FileHash -LiteralPath $kernelPath -Algorithm SHA256).Hash.ToLowerInvariant()
if ($kernelHash -ne $settings.kernel_sha256) { throw 'Kernel SHA-256 does not match preparation manifest.' }
$qemuExe = Join-Path $QemuDirectory 'qemu-system-x86_64.exe'
if (!(Test-Path -LiteralPath $qemuExe)) { throw "Missing $qemuExe" }
$runDirectory = Join-Path $settings.directory ('run-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
if (Test-Path -LiteralPath $runDirectory) { throw "Run directory already exists: $runDirectory" }
New-Item -ItemType Directory -Path $runDirectory -ErrorAction Stop | Out-Null
$serialPath = Join-Path $runDirectory 'serial.log'
$qemuArgs = @(
    '-machine','pc', '-accel','tcg,thread=multi', '-cpu','max',
    '-smp','4', '-m','2048',
    '-kernel',$kernelPath,
    '-drive',"file=$diskPath,format=qcow2,if=virtio",
    '-append','root=/dev/vda rw console=ttyS0 sbpipe.autorun=1 systemd.mask=serial-getty@ttyS0.service systemd.mask=getty@tty1.service panic=5',
    '-nic','none', '-display','none', '-monitor','none',
    '-serial',"file:$serialPath", '-no-reboot'
)
Write-Output "Running Ubuntu x86-64 / Linux $($settings.kernel_release), 4 vCPUs, offline. Serial log: $serialPath"
& $qemuExe @qemuArgs
$qemuStatus = $LASTEXITCODE
Write-Output "QEMU exit code: $qemuStatus"
$collector = Join-Path $PSScriptRoot '..\tools\collect_serial.py'
& python -X utf8 $collector --log $serialPath --output (Join-Path $runDirectory 'collected')
$collectStatus = $LASTEXITCODE
if ($qemuStatus -ne 0 -or $collectStatus -ne 0) {
    throw "Guest verification did not pass. Inspect $serialPath and any collected evidence."
}
