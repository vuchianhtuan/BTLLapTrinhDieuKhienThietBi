param(
    [Parameter(Mandatory=$true)][string]$Disk,
    [string]$InstallerIso,
    [string]$QemuDirectory = 'C:\Program Files\qemu',
    [int]$SshPort = 2224
)
$ErrorActionPreference = 'Stop'
$diskPath = (Resolve-Path -LiteralPath $Disk).Path
$qemuExe = Join-Path $QemuDirectory 'qemu-system-aarch64.exe'
$codePath = Join-Path $QemuDirectory 'share\edk2-aarch64-code.fd'
$varsTemplate = Join-Path $QemuDirectory 'share\edk2-arm-vars.fd'
$varsPath = "$diskPath.vars.fd"
foreach ($required in @($qemuExe, $codePath, $varsTemplate)) {
    if (!(Test-Path -LiteralPath $required)) { throw "Missing $required" }
}
if (!(Test-Path -LiteralPath $varsPath)) {
    Copy-Item -LiteralPath $varsTemplate -Destination $varsPath
}
$qemuArgs = @(
    '-machine','virt,gic-version=3', '-accel','tcg,thread=multi',
    '-cpu','cortex-a72', '-smp','4', '-m','2048',
    '-drive',"if=pflash,format=raw,readonly=on,file=$codePath",
    '-drive',"if=pflash,format=raw,file=$varsPath",
    '-drive',"if=none,id=os,format=qcow2,file=$diskPath",
    '-device','virtio-blk-pci,drive=os',
    '-device','virtio-net-pci,netdev=n0',
    '-netdev',"user,id=n0,hostfwd=tcp:127.0.0.1:$SshPort-:22",
    '-device','virtio-gpu-pci', '-device','qemu-xhci',
    '-device','usb-kbd', '-device','usb-tablet'
)
if ($InstallerIso) {
    $isoPath = (Resolve-Path -LiteralPath $InstallerIso).Path
    $qemuArgs += @('-drive',"if=none,id=cdrom,media=cdrom,format=raw,readonly=on,file=$isoPath",
                  '-device','virtio-scsi-pci,id=scsi0',
                  '-device','scsi-cd,drive=cdrom,bus=scsi0.0', '-boot','order=d')
}
# Interactive VM console requested by the task: keep the emulator visible.
& $qemuExe @qemuArgs
if ($LASTEXITCODE -ne 0) { throw "QEMU exited with code $LASTEXITCODE" }
