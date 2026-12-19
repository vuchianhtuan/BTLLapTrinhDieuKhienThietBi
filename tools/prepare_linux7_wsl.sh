#!/usr/bin/env bash
# Invoke manually in the user's normal Ubuntu WSL terminal.
# All builds use a private Linux directory. The original Lab image is read only.
set -Eeuo pipefail
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
project_dir=$(cd -- "$script_dir/.." && pwd)
bash -n "${BASH_SOURCE[0]}"
bash -n "$project_dir/run_tests.sh"
bash -n "$project_dir/tools/guest_run_linux7.sh"
downloads=${DOWNLOADS_DIR:-/mnt/d/LDD_Project}
work=${WORK_DIR:-"$HOME/OS_Labs/sbpipe-linux7"}
export_base=${EXPORT_DIR:-/mnt/c/Users/tuanv/AppData/Local/Temp/sbpipe-linux7}
source_disk=${LAB_ROOTFS:-"$HOME/rootfs.img"}
old_config=${LAB_CONFIG:-"$HOME/linux-5.15.163/.config"}
archive="$downloads/linux-7.0.tar.xz"
checks="$downloads/sha256sums.asc"
[[ -f $checks ]] || checks="$downloads/sha256sums.asc.txt"
[[ $EUID != 0 ]] || { echo 'Run as your ordinary WSL user; sudo is requested only for the disk copy.' >&2; exit 2; }
[[ $(uname -m) == x86_64 ]] || { echo 'Requires x86-64 build host.' >&2; exit 2; }
for cmd in make gcc bc bison flex openssl rsync python3 xz tar sha256sum \
           blkid e2fsck resize2fs truncate mount umount mountpoint sudo flock; do
    command -v "$cmd" >/dev/null || { echo "Missing command: $cmd" >&2; exit 2; }
done
[[ -f $archive && -f $checks ]] || { echo "Missing Linux 7.0 archive/checksums in $downloads" >&2; exit 2; }
[[ -f $source_disk ]] || { echo "Missing original Lab image: $source_disk" >&2; exit 2; }
fs_type=$(blkid -p -s TYPE -o value "$source_disk")
[[ $fs_type == ext4 ]] || {
    echo "Original Lab disk is not a direct ext4 image ($fs_type); inspect layout before continuing." >&2; exit 2;
}
qemu_img='/mnt/c/Program Files/qemu/qemu-img.exe'
[[ -f $qemu_img ]] || { echo "Missing Windows qemu-img: $qemu_img" >&2; exit 2; }
mkdir -p "$work" "$export_base"
work=$(realpath "$work")
[[ $work != / && $work != "$HOME" && $work != *' '* ]] || {
    echo 'WORK_DIR must be a private path without spaces.' >&2; exit 2;
}
exec 9>"$work/prepare.lock"
flock -n 9 || { echo 'Another preparation is already running.' >&2; exit 2; }
run_id=$(date -u +%Y%m%dT%H%M%SZ)-$$
out="$export_base/$run_id"
mkdir -p "$out"
exec > >(tee "$out/prepare.log") 2>&1
mount_dir=''
mounted=0
cleanup() {
    local status=$?
    trap - EXIT
    if ((mounted)); then sudo umount "$mount_dir" || status=1; fi
    printf 'PREPARE_EXIT=%s\n' "$status"
    exit "$status"
}
trap cleanup EXIT
echo "Output directory: $out"
echo "Private build directory: $work"
date -u --iso-8601=seconds
gcc --version
make --version
df -h "$work"
echo 'The original Lab QEMU guest must be shut down before its disk is copied.'
python3 - "$archive" "$checks" <<'PY'
from pathlib import Path
import hashlib,sys
src,checks=map(Path,sys.argv[1:])
records=[line.split() for line in checks.read_text('utf-8-sig').splitlines()
         if line.split() and line.split()[-1]=='linux-7.0.tar.xz']
if len(records)!=1: raise SystemExit('Cannot resolve a unique SHA-256 record')
h=hashlib.sha256()
with src.open('rb') as f:
    if f.read(6)!=bytes.fromhex('fd377a585a00'): raise SystemExit('Not an XZ archive')
    f.seek(0)
    for block in iter(lambda:f.read(8*1024*1024),b''): h.update(block)
if h.hexdigest()!=records[0][0].lower(): raise SystemExit('SHA-256 mismatch')
print('PASS Linux 7.0 SHA-256: '+h.hexdigest())
PY
src="$work/source/linux-7.0"
build="$work/kernel-build"
mkdir -p "$work/source" "$build"
if [[ ! -f $src/.sbpipe-extracted ]]; then
    echo 'Extracting source into the Linux filesystem...'
    tar -xJf "$archive" -C "$work/source"
    touch "$src/.sbpipe-extracted"
fi
cfg="$src/scripts/config"
if [[ -f $old_config ]]; then
    cp "$old_config" "$build/.config"
    # BASE_SMALL changed from an integer in 5.15 to a bool in 7.0.
    # Preserve the old choice without feeding an invalid numeric value to Kconfig.
    if grep -qx 'CONFIG_BASE_SMALL=0' "$build/.config"; then
        "$cfg" --file "$build/.config" --disable BASE_SMALL
    elif grep -qx 'CONFIG_BASE_SMALL=1' "$build/.config"; then
        "$cfg" --file "$build/.config" --enable BASE_SMALL
    fi
    make -C "$src" O="$build" olddefconfig
else
    echo 'Old Lab .config absent: starting from x86_64_defconfig.'
    make -C "$src" O="$build" x86_64_defconfig
fi
for opt in SMP MODULES MODULE_UNLOAD DEVTMPFS DEVTMPFS_MOUNT PCI VIRTIO_PCI \
           VIRTIO_BLK VIRTIO_NET EXT4_FS SERIAL_8250 SERIAL_8250_CONSOLE \
           PRINTK IKCONFIG IKCONFIG_PROC DEBUG_KERNEL DEBUG_ATOMIC_SLEEP \
           DEBUG_MUTEXES PROVE_LOCKING NET INET UNIX TMPFS PROC_FS SYSFS; do
    "$cfg" --file "$build/.config" --enable "$opt"
done
for opt in LOCALVERSION_AUTO MODULE_SIG MODULE_SIG_FORCE MODULE_SIG_ALL MODULE_COMPRESS_ALL \
           DEBUG_INFO DEBUG_INFO_BTF DEBUG_INFO_DWARF_TOOLCHAIN_DEFAULT \
           DEBUG_INFO_DWARF4 DEBUG_INFO_DWARF5 GCC_PLUGINS WERROR; do
    "$cfg" --file "$build/.config" --disable "$opt"
done
"$cfg" --file "$build/.config" --enable DEBUG_INFO_NONE \
       --set-str LOCALVERSION '-sbpipe' --set-str SYSTEM_TRUSTED_KEYS '' \
       --set-str SYSTEM_REVOCATION_KEYS ''
make -C "$src" O="$build" olddefconfig
grep -qx 'CONFIG_LOCALVERSION="-sbpipe"' "$build/.config" || {
    echo 'CONFIG_LOCALVERSION was not preserved in .config.' >&2; exit 1;
}
# olddefconfig writes .config; synchronize generated configuration before asking
# Kbuild for the release, then prepare the actual headers used by the build.
make -C "$src" O="$build" syncconfig
make -C "$src" O="$build" prepare
for opt in SMP MODULES MODULE_UNLOAD DEVTMPFS DEVTMPFS_MOUNT VIRTIO_PCI \
           VIRTIO_BLK VIRTIO_NET EXT4_FS SERIAL_8250_CONSOLE \
           DEBUG_ATOMIC_SLEEP PROVE_LOCKING; do
    grep -qx "CONFIG_$opt=y" "$build/.config" || {
        echo "Required built-in option did not survive olddefconfig: $opt" >&2; exit 1;
    }
done
base_version=$(make -s -C "$src" O="$build" kernelversion)
case "$base_version" in 7.0|7.0.0) ;; *)
    echo "Unexpected kernel source version: $base_version" >&2; exit 1;; esac
release=$(make -s -C "$src" O="$build" kernelrelease)
expected_release="${base_version}-sbpipe"
[[ $release == "$expected_release" ]] || {
    echo "Unexpected release: $release; expected $expected_release" >&2
    grep '^CONFIG_LOCALVERSION' "$build/.config" "$build/include/config/auto.conf" >&2 || true
    exit 1
}
[[ $(cat "$build/include/config/kernel.release") == "$release" ]] || {
    echo 'Generated kernel.release and Kbuild release disagree.' >&2; exit 1;
}
jobs=${JOBS:-4}
[[ $jobs =~ ^[0-9]+$ ]] && ((jobs>=1 && jobs<=16)) || exit 2
echo "Building $release with $jobs jobs. Incremental rebuilds reuse this directory."
make -C "$src" O="$build" -j"$jobs" bzImage modules 2>&1 | tee "$out/kernel-build.log"
cp "$build/arch/x86/boot/bzImage" "$out/bzImage"
cp "$build/.config" "$out/kernel.config"
printf '%s\n' "$release" >"$out/kernel-release.txt"

code="$work/sbpipe-src"
mkdir -p "$code"
rsync -a --exclude=.git --exclude=evidence --exclude=__pycache__ \
      --exclude='*.bundle' --exclude='*.pdf' --exclude='review-*.png' \
      --exclude=linux7_artifacts --exclude=downloads "$project_dir/" "$code/"
make -C "$code" KDIR="$build" clean
make -C "$code" KDIR="$build" -j2 all 2>&1 | tee "$out/build.log"
if grep -i 'warning:' "$out/build.log"; then echo 'Project build has warnings.' >&2; exit 1; fi
mutant="$work/mutant"
mkdir -p "$mutant"
cp "$code/sbpipe.c" "$code/Makefile" "$mutant/"
make -C "$mutant" KDIR="$build" clean
make -C "$mutant" KDIR="$build" BAD_WAIT=1 -j2 module 2>&1 | tee "$out/mutant-build.log"
if grep -i 'warning:' "$out/mutant-build.log"; then echo 'Mutant build has warnings.' >&2; exit 1; fi
[[ $(modinfo -F vermagic "$code/sbpipe.ko") == "$release "* ]]
[[ $(modinfo -F vermagic "$mutant/sbpipe.ko") == "$release "* ]]

payload="$out/payload"
mkdir -p "$payload/tests" "$payload/prebuilt"
cp "$code/sbpipe.c" "$code/Makefile" "$code/run_tests.sh" "$code/sbpipe.ko" "$payload/"
cp "$code/tests/"*.c "$code/tests/test_sbpipe" "$code/tests/stress_sbpipe" \
   "$code/tests/kmsg_watch" "$payload/tests/"
cp "$mutant/sbpipe.ko" "$payload/prebuilt/sbpipe-bad-wait.ko"
cp "$out/build.log" "$out/mutant-build.log" "$out/kernel-release.txt" "$payload/prebuilt/"
(
    cd "$payload"
    sha256sum sbpipe.c Makefile run_tests.sh sbpipe.ko tests/*.c \
        tests/test_sbpipe tests/stress_sbpipe tests/kmsg_watch \
        prebuilt/sbpipe-bad-wait.ko prebuilt/build.log prebuilt/mutant-build.log \
        prebuilt/kernel-release.txt >prebuilt/SHA256SUMS
    sha256sum --check --strict prebuilt/SHA256SUMS
)
echo 'Kernel, driver and tests built. Preparing a separate guest disk...'
image="$work/rootfs-$run_id.img"
[[ ! -e $image ]] || { echo "Refusing to overwrite $image" >&2; exit 1; }
cp --reflink=auto --sparse=always "$source_disk" "$image"
if (( $(stat -c %s "$image") < 12*1024*1024*1024 )); then truncate -s 12G "$image"; fi
set +e
e2fsck -f -p "$image"
fsck_status=$?
set -e
((fsck_status<=1)) || { echo "Image fsck failed: $fsck_status" >&2; exit 1; }
resize2fs "$image"
mount_dir="$work/mount-$run_id"
mkdir -p "$mount_dir"
mountpoint -q "$mount_dir" && { echo 'Mount directory unexpectedly already mounted.' >&2; exit 1; }
sudo mount -t ext4 -o loop "$image" "$mount_dir"
mounted=1
for relative in lib/modules opt/sbpipe etc/systemd/system etc/os-release; do
    resolved=$(realpath -m "$mount_dir/$relative")
    [[ $resolved == "$mount_dir/"* ]] || {
        echo "Guest symlink escapes its mounted disk: $relative -> $resolved" >&2; exit 1;
    }
done
guest_os=$( . "$mount_dir/etc/os-release"; printf '%s' "$ID")
[[ $guest_os == ubuntu ]] || { echo "Original guest is not Ubuntu: $guest_os" >&2; exit 1; }
sudo make -C "$src" O="$build" INSTALL_MOD_PATH="$mount_dir" INSTALL_MOD_STRIP=1 modules_install
sudo mkdir -p "$mount_dir/opt/sbpipe"
sudo cp -a "$payload/." "$mount_dir/opt/sbpipe/"
sudo install -m 0755 "$project_dir/tools/guest_run_linux7.sh" "$mount_dir/opt/sbpipe/run-onboot.sh"
cat >"$out/sbpipe-verify.service" <<'UNIT'
[Unit]
Description=Run sbpipe verification in the dedicated Linux 7.0 guest
After=local-fs.target
ConditionKernelCommandLine=sbpipe.autorun=1

[Service]
Type=oneshot
ExecStart=/bin/bash /opt/sbpipe/run-onboot.sh
StandardInput=null
StandardOutput=tty
StandardError=tty
TTYPath=/dev/ttyS0
TimeoutStartSec=infinity

[Install]
WantedBy=multi-user.target
UNIT
sudo install -m 0644 "$out/sbpipe-verify.service" "$mount_dir/etc/systemd/system/sbpipe-verify.service"
sudo mkdir -p "$mount_dir/etc/systemd/system/multi-user.target.wants"
sudo ln -s ../sbpipe-verify.service "$mount_dir/etc/systemd/system/multi-user.target.wants/sbpipe-verify.service"
sync
sudo umount "$mount_dir"
mounted=0
echo 'Converting the separate guest image to qcow2 for Windows QEMU...'
"$qemu_img" convert -p -f raw -O qcow2 "$(wslpath -w "$image")" "$(wslpath -w "$out/rootfs-sbpipe.qcow2")"
"$qemu_img" check "$(wslpath -w "$out/rootfs-sbpipe.qcow2")"
python3 - "$out" "$project_dir" <<'PY'
from pathlib import Path
import json,hashlib,subprocess,sys
out,project=map(Path,sys.argv[1:])
def win(p): return subprocess.check_output(['wslpath','-w',str(p)],text=True).strip()
manifest={'status':'prepared','kernel_release':(out/'kernel-release.txt').read_text().strip(),
          'directory':win(out),'kernel':win(out/'bzImage'),'disk':win(out/'rootfs-sbpipe.qcow2'),
          'vcpus':4,'ram_mib':2048,'autorun':True,
          'kernel_sha256':hashlib.sha256((out/'bzImage').read_bytes()).hexdigest()}
(out/'READY.json').write_text(json.dumps(manifest,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
notice=project/'vm'/'linux7-ready.json'
notice.write_text(json.dumps(manifest,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
print('READY: '+win(notice))
print('Build and disk preparation completed. Runtime tests have NOT run yet.')
PY
