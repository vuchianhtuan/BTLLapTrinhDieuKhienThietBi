#!/usr/bin/env bash
# Run in a platform allowed by the assignment; never force module unload.
set -Eeuo pipefail
cd -- "$(dirname -- "${BASH_SOURCE[0]}")"
[[ $EUID == 0 ]] || { echo 'Run: sudo bash run_tests.sh' >&2; exit 2; }
machine_arch=$(uname -m)
kernel_release=$(uname -r)
case "$machine_arch" in
    aarch64)
        [[ -r /proc/device-tree/compatible ]] || { echo 'Missing ARM virt device tree.' >&2; exit 2; }
        tr '\0' '\n' </proc/device-tree/compatible | grep -q 'linux,dummy-virt' || {
            echo 'Requires QEMU ARM64 machine virt.' >&2; exit 2;
        }
        ;;
    x86_64)
        os_id=$( . /etc/os-release; printf '%s' "$ID")
        [[ $os_id == ubuntu ]] || { echo 'x86-64 platform must be Ubuntu.' >&2; exit 2; }
        case "$kernel_release" in 7.0|7.0-*|7.0.*) ;; *)
            echo 'x86-64 platform requires Linux 7.0 per assignment.' >&2; exit 2;; esac
        [[ $kernel_release != *microsoft* ]] || { echo 'Run in the QEMU guest, not WSL.' >&2; exit 2; }
        ;;
    *) echo "Unsupported architecture: $machine_arch" >&2; exit 2;;
esac
(( $(getconf _NPROCESSORS_ONLN) >= 2 )) || { echo 'Requires at least 2 vCPUs.' >&2; exit 2; }
[[ ! -d /sys/module/sbpipe ]] || { echo 'sbpipe already loaded; close users and unload it first.' >&2; exit 2; }
prebuilt=${PREBUILT:-0}
[[ $prebuilt == 0 || $prebuilt == 1 ]] || exit 2
for cmd in timeout dmesg tee grep stat; do command -v "$cmd" >/dev/null; done
if [[ $prebuilt == 0 ]]; then
    for cmd in make cc; do command -v "$cmd" >/dev/null; done
else
    command -v sha256sum >/dev/null
    [[ -f prebuilt/SHA256SUMS && -f prebuilt/kernel-release.txt ]]
    [[ $(cat prebuilt/kernel-release.txt) == "$kernel_release" ]] || {
        echo 'Prebuilt kernel release does not match running guest.' >&2; exit 2;
    }
    sha256sum --check --strict prebuilt/SHA256SUMS
fi
seconds=${STRESS_SECONDS:-60}
[[ $seconds =~ ^[0-9]+$ ]] && ((seconds>=60 && seconds<=3600)) || exit 2
log="evidence/run-$(date -u +%Y%m%dT%H%M%SZ)-$$"
mkdir -p "$log"
exec > >(tee "$log/console.log") 2>&1
owned=0
watch_pid=''
cleanup() {
    local status=$? watcher_status=0
    trap - EXIT
    set +e
    if ((owned)); then timeout --kill-after=2s 5s rmmod sbpipe || status=1; fi
    if [[ -n $watch_pid ]]; then
        kill -TERM "$watch_pid" 2>/dev/null
        wait "$watch_pid"; watcher_status=$?
        if ((watcher_status)); then status=1; fi
    fi
    dmesg --raw >"$log/dmesg.final.raw" || status=1
    printf 'exit_code=%s\n' "$status" >"$log/exit-status.txt"
    printf 'Evidence: %s; exit=%s\n' "$log" "$status"
    exit "$status"
}
trap cleanup EXIT
{
    date -u --iso-8601=seconds
    uname -a
    getconf _NPROCESSORS_ONLN
    if [[ -r /proc/device-tree/compatible ]]; then tr '\0' '\n' </proc/device-tree/compatible; fi
    cat /etc/os-release
    if [[ $prebuilt == 0 ]]; then cc --version; make --version;
    else echo 'Prebuilt binaries; compiler versions and build output in build.log'; fi
    if [[ -r /proc/config.gz ]]; then zcat /proc/config.gz;
    elif [[ -r /boot/config-$(uname -r) ]]; then cat "/boot/config-$(uname -r)";
    else echo 'Kernel config not exposed'; fi
} >"$log/environment.txt"
dmesg --raw >"$log/dmesg.initial.raw"
if [[ $prebuilt == 0 ]]; then
    make clean
    make -j2 2>&1 | tee "$log/build.log"
else
    cp prebuilt/build.log "$log/build.log"
    cp prebuilt/SHA256SUMS "$log/prebuilt-SHA256SUMS.txt"
fi
if grep -i 'warning:' "$log/build.log"; then echo 'FAIL warning-free build'; exit 1; fi
./tests/kmsg_watch "$log/kmsg.raw" "$log/kmsg.ready" &
watch_pid=$!
for ((i=0;i<200;i++)); do
    [[ -f $log/kmsg.ready ]] && break
    kill -0 "$watch_pid" || { echo 'FAIL dmesg monitor exited'; exit 1; }
    sleep .01
done
[[ -f $log/kmsg.ready ]] || { echo 'FAIL dmesg monitor not ready'; exit 1; }
printf 'test\tcontext\tstatus\n' >"$log/results.tsv"
pass() { printf '%s\t%s\tPASS\n' "$1" "$2" >>"$log/results.tsv"; echo "PASS $1 $2"; }
load() {
    local expected=${2:-4096}
    if (($# > 1)); then insmod "$1" capacity="$2"; else insmod "$1"; fi
    owned=1
    if command -v udevadm >/dev/null; then udevadm settle; fi
    for ((i=0;i<200;i++)); do
        [[ -c /dev/sbpipe0 && -c /dev/sbpipe1 ]] && break
        sleep .01
    done
    [[ -c /dev/sbpipe0 && -c /dev/sbpipe1 ]]
    [[ $(cat /sys/module/sbpipe/parameters/capacity) == "$expected" ]]
}
nodes() {
    local a b ah al bh bl
    local class_nodes=(/sys/class/sbpipe/*)
    [[ ${#class_nodes[@]} == 2 ]]
    a=$(cat /sys/class/sbpipe/sbpipe0/dev)
    b=$(cat /sys/class/sbpipe/sbpipe1/dev)
    [[ ${a%:*} == "${b%:*}" && ${a#*:} == 0 && ${b#*:} == 1 ]]
    read -r ah al < <(stat -c '%t %T' /dev/sbpipe0)
    read -r bh bl < <(stat -c '%t %T' /dev/sbpipe1)
    ((16#$ah == ${a%:*} && 16#$al == 0 && 16#$bh == ${b%:*} && 16#$bl == 1))
    [[ -e /sys/dev/char/$a && -e /sys/dev/char/$b ]]
    grep -Eq "^[[:space:]]*${a%:*}[[:space:]]+sbpipe$" /proc/devices
    pass T01 "major/minor=$a,$b capacity=$1"
}
unload_check() {
    local a b hold
    a=$(cat /sys/class/sbpipe/sbpipe0/dev)
    b=$(cat /sys/class/sbpipe/sbpipe1/dev)
    for node in /dev/sbpipe0 /dev/sbpipe1; do
        exec {hold}<>"$node"
        if rmmod sbpipe; then echo 'FAIL T12 unloaded with open file'; owned=0; exit 1; fi
        [[ -d /sys/module/sbpipe ]]
        exec {hold}>&-
    done
    rmmod sbpipe
    owned=0
    if command -v udevadm >/dev/null; then udevadm settle; fi
    [[ ! -e /sys/dev/char/$a && ! -e /sys/dev/char/$b ]]
    check_removed /proc/devices
    pass T12 "busy on each node; cleanup $a,$b"
}
check_removed() {
    local rc=0
    [[ ! -e /sys/module/sbpipe && ! -e /sys/class/sbpipe && ! -e /dev/sbpipe0 && ! -e /dev/sbpipe1 ]]
    grep -E '^[[:space:]]*[0-9]+[[:space:]]+sbpipe$' "$1" || rc=$?
    case $rc in
        1) return 0 ;;
        0) echo 'FAIL T12 sbpipe still registered' >&2 ;;
        *) echo "FAIL T12 cannot read $1" >&2 ;;
    esac
    return 1
}
load ./sbpipe.ko
nodes 'default=4096'
unload_check
for capacity in 64 65 4096; do
    load ./sbpipe.ko "$capacity"
    nodes "$capacity"
    for dev in /dev/sbpipe0 /dev/sbpipe1; do
        timeout --kill-after=3s 90s ./tests/test_sbpipe "$dev" | tee "$log/functional-$capacity-${dev##*/}.log"
        for id in T02 T03 T04 T05 T06 T07 T08 T09 T10 T11 T15; do
            [[ $(grep -Fxc "PASS $id" "$log/functional-$capacity-${dev##*/}.log") == 1 ]] ||
                { echo "FAIL missing or duplicate result for $id"; exit 1; }
            pass "$id" "capacity=$capacity $dev"
        done
    done
    unload_check
done
# Invalid atomic capacity must be rejected without publishing resources.
if insmod ./sbpipe.ko capacity=63; then owned=1; echo 'FAIL invalid capacity accepted'; exit 1; fi
if command -v udevadm >/dev/null; then udevadm settle; fi
check_removed /proc/devices
pass T16 'capacity=63 rejected'
for dev in /dev/sbpipe0 /dev/sbpipe1; do
    load ./sbpipe.ko 4096
    timeout --kill-after=3s "$((seconds+60))s" ./tests/stress_sbpipe "$dev" "$seconds" | tee "$log/stress-${dev##*/}.log"
    grep -q '^PASS T13 elapsed_seconds=' "$log/stress-${dev##*/}.log"
    pass T13 "$dev 4 writers + 4 readers >=$seconds seconds"
    unload_check
done
# Same source, one intentional defect; production object remains untouched.
if [[ $prebuilt == 0 ]]; then
    mutant=$(mktemp -d "$log/mutant.XXXXXX")
    cp sbpipe.c Makefile "$mutant/"
    make -C "$mutant" module BAD_WAIT=1 -j2 2>&1 | tee "$log/mutant-build.log"
    mutant_module="$mutant/sbpipe.ko"
else
    cp prebuilt/mutant-build.log "$log/mutant-build.log"
    mutant_module=prebuilt/sbpipe-bad-wait.ko
fi
if grep -i 'warning:' "$log/mutant-build.log"; then echo 'FAIL mutant build warning'; exit 1; fi
load "$mutant_module" 4096
set +e
timeout --kill-after=3s 8s ./tests/test_sbpipe /dev/sbpipe0 T04 >"$log/mutant-test.log" 2>&1
mutant_status=$?
set -e
cat "$log/mutant-test.log"
echo "T04 mutant exit=$mutant_status"
[[ $mutant_status == 124 ]] || { echo "FAIL mutant expected timeout=124 got=$mutant_status"; exit 1; }
grep -q '^RUN T04 ' "$log/mutant-test.log"
timeout --kill-after=2s 5s rmmod sbpipe
owned=0
if command -v udevadm >/dev/null; then udevadm settle; fi
check_removed /proc/devices
pass T17 'bad wait-under-mutex detected by T04 timeout (normal T04 passed)'
kill -TERM "$watch_pid"
wait "$watch_pid"
watch_pid=''
pass T14 'no Oops/BUG/WARNING/debug diagnostics or kmsg overrun during tests'
echo 'ALL TESTS PASS'
