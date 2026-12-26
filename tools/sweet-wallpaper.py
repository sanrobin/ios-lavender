#!/usr/bin/env python3
"""A picture in place of iOS 16's default wallpaper (7400), until Photos' own wallpaper editor works.

  sweet-wallpaper.py PICTURE ORIGINALS   ORIGINALS: folder with the image's own Background.caml, Floating.caml,
                                         Foreground.caml (main.caml of the three .ca packages, 375w-812h@3x)
  sweet-wallpaper.py undo                Apple's files again

sweet-gputest (go file "wpr") moves the files into /Library/Wallpaper; it keeps each file it replaces as
FILE.sweet-orig. The phone shows the change after a restart. The picture is cut to the screen's shape (centre).
"""
import os, re, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
BASE = '/Library/Wallpaper/Collections/iOS_16~iphone.wallpaperCollection/Wallpapers/7400.WWDC_2022-375w-812h@3x~iphone.wallpaper/7400.WWDC_2022_%s-375w-812h@3x~iphone.ca/'
W, H = 1125, 2436
LAYER = ('<CALayer allowsEdgeAntialiasing="1" allowsGroupOpacity="1" bounds="0 0 392 849" contentsFormat="RGBA8" hidden="0" '
         'name="Photo" position="195 422"><contents type="CGImage" src="assets/Photo.jpg"/></CALayer>')


def put(local, remote):
    subprocess.run([sys.executable, os.path.join(HERE, 'sweet-file.py'), 'put', local, remote, '644'], check=True)


def hide(caml, name):
    out, n = re.subn(r'hidden="0" name="%s"' % name, 'hidden="1" name="%s"' % name, caml)
    if n != 1:
        sys.exit('%s: %d layers of that name' % (name, n))
    return out


def main():
    if len(sys.argv) not in (2, 3):
        sys.exit(__doc__)
    t = tempfile.mkdtemp()
    names = {k: BASE % k + 'main.caml' for k in ('Background', 'Floating', 'Foreground')}
    lines = []
    if sys.argv[1] == 'undo':
        lines = ['undo ' + p for p in names.values()]
    else:
        from PIL import Image, ImageOps
        im = ImageOps.exif_transpose(Image.open(sys.argv[1])).convert('RGB')
        jpg = os.path.join(t, 'Photo.jpg')
        ImageOps.fit(im, (W, H), Image.LANCZOS).save(jpg, quality=92)
        c = {k: open(os.path.join(sys.argv[2], k + '.caml'), newline='', encoding='utf-8').read() for k in names}
        end = '</CAGradientLayer>'
        if c['Background'].count(end) != 1:
            sys.exit('Background.caml: not the file expected')
        c['Background'] = hide(hide(c['Background'], 'Leg Animations'), 'Head Animations').replace(end, end + LAYER)
        c['Floating'] = hide(c['Floating'], 'Arm Animations')
        c['Foreground'] = hide(c['Foreground'], 'Body Animations')
        put(jpg, '/private/var/sweet-wp-photo')
        lines = ['put /private/var/sweet-wp-photo ' + BASE % 'Background' + 'assets/Photo.jpg']
        for k, p in names.items():
            f = os.path.join(t, k)
            open(f, 'w', newline='', encoding='utf-8').write(c[k])
            put(f, '/private/var/sweet-wp-' + k)
            lines.append('put /private/var/sweet-wp-%s %s' % (k, p))
    f = os.path.join(t, 'list')
    open(f, 'w', newline='').write('\n'.join(lines) + '\n#' + ' ' * 1200 + '\n')
    put(f, '/private/var/sweet-wp.txt')
    open(f, 'w', newline='').write('wpr\n')
    put(f, '/private/var/sweet-go-compute')


main()
