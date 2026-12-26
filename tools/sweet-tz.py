#!/usr/bin/env python3
"""The phone's time zone, from the PC: sweet-tz.py ZONE, for example Europe/Paris.

sweet-gputest (go file "tz") sets the link /var/db/timezone/localtime, as Apple's tzlinkd does.
"""
import os, re, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))


def put(text, remote):
    with tempfile.TemporaryDirectory() as t:
        f = os.path.join(t, 'f')
        open(f, 'w', newline='').write(text)
        subprocess.run([sys.executable, os.path.join(HERE, 'sweet-file.py'), 'put', f, remote, '644'], check=True)


if len(sys.argv) != 2 or not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_+/-]{1,50}', sys.argv[1]):
    sys.exit(__doc__)
put(sys.argv[1].ljust(62) + '\n', '/private/var/sweet-tz.txt')
put('tz\n', '/private/var/sweet-go-compute')
