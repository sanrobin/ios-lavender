#!/usr/bin/env python3
"""Add a run-once root job to launchd's job cache (SWEET bring-up).

  add-launchd-job.py IN.plist OUT.plist LABEL PROGRAM [LOG]

IN is /System/Library/xpc/launchd.plist (binary plist; launchd reads it when
booted with launchd_unsecure_cache=1). The job runs PROGRAM once at load, as
root, with stdout and stderr to LOG (default /private/var/sweet-LABEL.log).
Run again with the same LABEL to replace the job.
"""
import plistlib, sys


def main():
    if len(sys.argv) < 5:
        sys.exit(__doc__)
    src, dst, label, program = sys.argv[1:5]
    log = sys.argv[5] if len(sys.argv) > 5 else '/private/var/sweet-%s.log' % label
    with open(src, 'rb') as f:
        plist = plistlib.load(f)
    daemons = plist['LaunchDaemons']
    key = '/System/Library/LaunchDaemons/%s.plist' % label
    daemons[key] = {
        'Label': label,
        'ProgramArguments': [program],
        'RunAtLoad': True,
        'LaunchOnlyOnce': True,
        'UserName': 'root',
        'StandardOutPath': log,
        'StandardErrorPath': log,
    }
    with open(dst, 'wb') as f:
        plistlib.dump(plist, f, fmt=plistlib.FMT_BINARY)
    print('%s: %d jobs, %s added' % (dst, len(daemons), label))


main()
