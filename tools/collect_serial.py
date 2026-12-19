"""Recover original guest evidence bytes from a local QEMU serial transcript."""
from pathlib import Path
import argparse
import base64
import csv
import hashlib
import json
import re
import tarfile
import sys


def main():
    if hasattr(sys.stdout, 'reconfigure'):
        sys.stdout.reconfigure(encoding='utf-8')
    ap = argparse.ArgumentParser()
    ap.add_argument('--log', type=Path, required=True)
    ap.add_argument('--output', type=Path, required=True)
    args = ap.parse_args()
    text = args.log.read_bytes().decode('utf-8', errors='replace')
    # A fresh serial file is used for each boot. Do not combine different runs.
    hashes = re.findall(r'SBPIPE_ARCHIVE_SHA256=([0-9a-f]{64})', text)
    statuses = re.findall(r'SBPIPE_SUITE_EXIT=([0-9]+)', text)
    run_markers = re.findall(r'(?m)^Evidence: evidence/(run-[A-Za-z0-9-]+); exit=([0-9]+)\r?$', text)
    if len(hashes) != 1 or len(statuses) != 1:
        raise SystemExit('Missing or ambiguous archive/status markers; inspect serial.log.')
    if len(run_markers) != 1 or run_markers[0][1] != statuses[0]:
        raise SystemExit('Missing or inconsistent fresh-run receipt marker; inspect serial.log.')
    if text.count('SBPIPE_ARCHIVE_BEGIN') != 1 or text.count('SBPIPE_ARCHIVE_END') != 1:
        raise SystemExit('Incomplete guest evidence transmission; inspect serial.log.')
    body = text.split('SBPIPE_ARCHIVE_BEGIN', 1)[1].split('SBPIPE_ARCHIVE_END', 1)[0]
    lines = []
    for line in body.splitlines():
        match = re.fullmatch(r'SBPIPE_DATA:([A-Za-z0-9+/=]+)', line.strip())
        if match:
            lines.append(match[1])
    raw = base64.b64decode(''.join(lines), validate=True)
    if hashlib.sha256(raw).hexdigest() != hashes[0]:
        raise SystemExit('Evidence SHA-256 mismatch; no runtime PASS can be claimed.')
    args.output.mkdir(parents=True, exist_ok=False)
    archive = args.output / 'guest-evidence.tar.gz'
    archive.write_bytes(raw)
    root = args.output.resolve()
    with tarfile.open(archive, 'r:gz') as tf:
        members = tf.getmembers()
        for member in members:
            path = Path(member.name)
            if path.is_absolute() or '..' in path.parts or not (member.isfile() or member.isdir()):
                raise SystemExit('Unsupported or unsafe archive member.')
            (root / path).resolve().relative_to(root)
        tf.extractall(root, members=members, filter='data')
    receipts = sorted((root / 'evidence').glob('run-*/exit-status.txt'))
    # Preserve previous attempts, but evaluate only the run explicitly named by
    # this fresh serial transcript. Never substitute an older successful run.
    selected = root / 'evidence' / run_markers[0][0] / 'exit-status.txt'
    latest = selected if selected.is_file() else None
    receipt_ok = latest is not None and latest.read_text().strip() == 'exit_code=0'
    coverage_ok = False
    if latest is not None:
        run = latest.parent
        rows = []
        if (run / 'results.tsv').is_file():
            with (run / 'results.tsv').open(encoding='utf-8') as f:
                rows = list(csv.DictReader(f, delimiter='\t'))
        required = {f'T{i:02}' for i in range(1, 18)}
        coverage_ok = required <= {r.get('test') for r in rows if r.get('status') == 'PASS'}
        coverage_ok = coverage_ok and all(r.get('status') == 'PASS' for r in rows)
        coverage_ok = coverage_ok and (run / 'console.log').is_file() and 'ALL TESTS PASS' in (run / 'console.log').read_text(errors='replace')
    suite_status = int(statuses[0])
    result = {'suite_exit': suite_status, 'receipt_matches_success': receipt_ok, 'all_cases_passed': coverage_ok,
              'selected_run': run_markers[0][0], 'previous_runs': max(0, len(receipts)-(1 if latest else 0)),
              'archive_sha256': hashes[0], 'evidence': str(root / 'evidence')}
    (root / 'collection.json').write_text(json.dumps(result, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    print(json.dumps(result, ensure_ascii=False))
    if suite_status != 0 or not receipt_ok or not coverage_ok:
        raise SystemExit(1)


if __name__ == '__main__':
    main()
