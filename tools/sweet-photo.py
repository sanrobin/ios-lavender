#!/usr/bin/env python3
"""sweet-photo.py PICTURE...: puts up to 9 pictures from the PC into the phone's Photos library.

Over the USB network, with sweet-file.py and sweet-gputest's "pho" command (tools/ios/photoadd.c).
Pictures that are not JPEG are converted (needs Pillow)."""
import io
import os
import subprocess
import sys
import tempfile

put = [sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), 'sweet-file.py'), 'put']
if not 2 <= len(sys.argv) <= 10:
    sys.exit(__doc__)
with tempfile.TemporaryDirectory() as t:
    for i, p in enumerate(sys.argv[1:], 1):
        b = open(p, 'rb').read()
        if b[:3] != b'\xff\xd8\xff':
            from PIL import Image, ImageOps
            o = io.BytesIO()
            ImageOps.exif_transpose(Image.open(p)).convert('RGB').save(o, 'JPEG', quality=95)
            b = o.getvalue()
        f = os.path.join(t, 'p')
        open(f, 'wb').write(b)
        subprocess.check_call(put + [f, '/private/var/sweet-photo-%d.jpg' % i, '644'])
    open(f, 'w').write('pho')
    subprocess.check_call(put + [f, '/private/var/sweet-go-compute', '644'])
print('asked for %d; "photo:" lines of the live log say how it went' % (len(sys.argv) - 1))
