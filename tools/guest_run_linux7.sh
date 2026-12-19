#!/usr/bin/env bash
# Runs only in the new task-specific disk image, via systemd.
set -uo pipefail
cd /opt/sbpipe
printf '\nSBPIPE_AUTORUN_START\n'
PREBUILT=1 STRESS_SECONDS=60 bash ./run_tests.sh
suite_status=$?
printf '\nSBPIPE_SUITE_EXIT=%s\n' "$suite_status"
# Preserve original evidence bytes; transport the archive over the serial console.
archive=/tmp/sbpipe-evidence.tar.gz
if tar -czf "$archive" evidence prebuilt/kernel-release.txt; then
    printf '\nSBPIPE_ARCHIVE_SHA256=%s\n' "$(sha256sum "$archive" | cut -d' ' -f1)"
    printf 'SBPIPE_ARCHIVE_BEGIN\n'
    base64 -w 76 "$archive" | sed 's/^/SBPIPE_DATA:/'
    printf 'SBPIPE_ARCHIVE_END\n'
else
    printf 'SBPIPE_ARCHIVE_ERROR\n'
fi
printf 'SBPIPE_AUTORUN_COMPLETE status=%s\n' "$suite_status"
sync
systemctl --no-block poweroff
exit "$suite_status"
