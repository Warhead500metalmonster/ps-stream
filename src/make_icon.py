# Turns docs/icon.svg into app.ico and docs/icon.png: python -I make_icon.py
# Needs rsvg-convert (MSYS2 package mingw-w64-x86_64-librsvg) on the PATH.
import os, re, struct, subprocess

here = os.path.dirname(os.path.abspath(__file__))
docs = os.path.join(here, '..', 'docs')
svg = open(os.path.join(docs, 'icon.svg'), encoding='utf-8').read()
# The gamepad buttons turn to smudges on the smallest icons
plain, found = re.subn(r'<g id="buttons">.*?</g>', '', svg, flags=re.S)
assert found == 1

def render(size):
    source = plain if size < 32 else svg
    return subprocess.run(['rsvg-convert', '-w', str(size), '-h', str(size)], input=source.encode(),
                          stdout=subprocess.PIPE, check=True).stdout

sizes = [16, 20, 24, 32, 40, 48, 64, 128, 256]
images = [render(s) for s in sizes]
offset = 6 + 16 * len(sizes)
out = struct.pack('<HHH', 0, 1, len(sizes))
for size, image in zip(sizes, images):
    out += struct.pack('<BBBBHHII', size % 256, size % 256, 0, 0, 1, 32, len(image), offset)
    offset += len(image)
open(os.path.join(here, 'app.ico'), 'wb').write(out + b''.join(images))
open(os.path.join(docs, 'icon.png'), 'wb').write(images[-1])
print('ok')
