#!/usr/bin/env python3
"""Builds the interactive 3D viewer in docs/viewer from holder.scad, and the
small 3D model shown inside the main README.

    python3 hardware/viewer/build.py

Needs OpenSCAD on the PATH. Pillow is optional (it refreshes the still picture
shown while the model loads). Run hardware/build.sh first so the print files
and docs/holder.png are up to date; `hardware/build.sh` does both.
"""
import base64
import json
import math
import os
import re
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
OUT = os.path.join(ROOT, 'docs', 'viewer')
REPO = 'https://github.com/evilgenius79/Esp32-WiFi-source-locator'
PIECES = ['hub', 'handle', 'clamp', 'cradle', 'latches', 'pcb', 'copper', 'sma', 'plug',
          'xiaopcb', 'metal', 'cable', 'tabbody', 'gpstop', 'gpsbase']
WORDS = {3: 'Three', 4: 'Four', 5: 'Five', 6: 'Six', 7: 'Seven', 8: 'Eight'}


def triangles(path):
    """Vertices of a binary STL as a flat list of floats (x, y, z per corner)."""
    data = open(path, 'rb').read()
    count = struct.unpack_from('<I', data, 80)[0]
    if len(data) != 84 + 50 * count:
        sys.exit('%s is not a binary STL' % path)
    out = []
    for i in range(count):
        out.extend(struct.unpack_from('<9f', data, 84 + 50 * i + 12))
    return out


def fmt(mm):
    return ('%.1f' % mm).rstrip('0').rstrip('.')


def readme_model():
    """GitHub shows a text-format STL in a README as a model you can turn.
    Export the simplified model and write it between the markers, as compactly
    as the format allows (half-millimetre steps)."""
    with tempfile.TemporaryDirectory() as tmp:
        stl = os.path.join(tmp, 'low.stl')
        job = subprocess.run(['openscad', '-o', stl, '--export-format', 'binstl', '-D', 'part="none"',
                              os.path.join(HERE, 'lowpoly.scad')], capture_output=True, text=True)
        if job.returncode != 0:
            sys.exit('OpenSCAD failed on lowpoly.scad:\n' + job.stderr)
        v = triangles(stl)

    def num(x, places):
        text = ('%.*f' % (places, x)).rstrip('0').rstrip('.')
        return '0' if text in ('', '-0') else text

    lines = ['solid holder']
    for i in range(0, len(v), 9):
        p = [tuple(round(c * 2) / 2 for c in v[i + 3 * k:i + 3 * k + 3]) for k in range(3)]
        a = [p[1][k] - p[0][k] for k in range(3)]
        b = [p[2][k] - p[0][k] for k in range(3)]
        n = (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
        length = math.sqrt(sum(c * c for c in n))
        if length < 1e-9:
            continue   # rounding flattened this triangle to nothing
        lines.append('facet normal ' + ' '.join(num(c / length, 2) for c in n))
        lines.append('outer loop')
        lines.extend('vertex ' + ' '.join(num(c, 1) for c in q) for q in p)
        lines.append('endloop')
        lines.append('endfacet')
    lines.append('endsolid holder')

    path = os.path.join(ROOT, 'README.md')
    text = open(path).read()
    m = re.search(r'(<!-- model:start[^\n]*-->\n).*?(<!-- model:end -->)', text, re.S)
    if not m:
        sys.exit('README.md has no model:start / model:end markers')
    block = '```stl\n' + '\n'.join(lines) + '\n```\n'
    with open(path, 'w') as f:
        f.write(text[:m.end(1)] + block + text[m.start(2):])
    print('README.md: 3D model of %d triangles, %d KB' % ((len(lines) - 2) // 7, len(block) // 1024))


def main():
    os.makedirs(OUT, exist_ok=True)
    records, dims = [], {}
    with tempfile.TemporaryDirectory() as tmp:
        jobs = []
        for piece in PIECES:   # one OpenSCAD run per piece, all at once
            stl = os.path.join(tmp, piece + '.stl')
            jobs.append((piece, stl, subprocess.Popen(
                ['openscad', '-o', stl, '--export-format', 'binstl', '-D', 'part="none"',
                 '-D', 'piece="%s"' % piece, os.path.join(HERE, 'export.scad')],
                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)))
        for piece, stl, job in jobs:
            log = job.communicate()[0]
            if job.returncode != 0 or not os.path.exists(stl):
                sys.exit('OpenSCAD failed on "%s":\n%s' % (piece, log))
            for name, value in re.findall(r'(\w+) = (-?[\d.]+)', ''.join(l for l in log.splitlines() if l.startswith('ECHO'))):
                dims[name] = float(value) if '.' in value else int(value)
            verts = triangles(stl)
            steps = [round(v * 50) for v in verts]   # 0.02 mm steps fit in 16 bits
            if max(abs(s) for s in steps) > 32767:
                sys.exit('"%s" is too large for the viewer format' % piece)
            packed = struct.pack('<%dh' % len(steps), *steps)
            records.append({'id': piece, 'tris': len(verts) // 9, 'q': base64.b64encode(packed).decode()})

    with open(os.path.join(OUT, 'model.json'), 'w') as f:   # one record per line
        f.write('[\n' + ',\n'.join(json.dumps(r, separators=(',', ':')) for r in records) + '\n]\n')

    sizes = {}   # bed size of each printed part, from the exported print files
    for part in ('hub', 'clamp', 'cradle', 'latch', 'handle'):
        v = triangles(os.path.join(ROOT, 'hardware', 'stl', part + '.stl'))
        ext = [max(v[k::3]) - min(v[k::3]) for k in range(3)]
        sizes[part] = ' × '.join(fmt(e) for e in ext) + ' mm'

    page = open(os.path.join(HERE, 'template.html')).read()
    screen = base64.b64encode(open(os.path.join(ROOT, 'docs', 'hunt.png'), 'rb').read()).decode()
    n = dims['n_ant']
    for key, value in {
        '__SCREEN_B64__': screen,
        '__DIMS__': json.dumps(dims),
        '__SIZES__': json.dumps(sizes, ensure_ascii=False),
        '__SPAN__': fmt(2 * (dims['r_back'] + dims['ant_len'])),
        '__N_WORD__': WORDS.get(n, str(n)),
        '__STEP__': fmt(360 / n),
        '__ANT_W__': fmt(dims['ant_w_back']),
        '__ANT_T__': fmt(dims['ant_t']),
        '__REPO__': REPO,
    }.items():
        if key not in page:
            sys.exit('template.html has no %s' % key)
        page = page.replace(key, value)
    with open(os.path.join(OUT, 'index.html'), 'w') as f:
        f.write(page)

    try:
        from PIL import Image
        im = Image.open(os.path.join(ROOT, 'docs', 'holder.png')).convert('RGB')
        w, h = im.size
        im = im.crop((int(w * 0.086), int(h * 0.086), int(w * 0.914), int(h * 0.914))).resize((870, 652), Image.LANCZOS)
        im.save(os.path.join(OUT, 'poster.jpg'), quality=82, optimize=True)
    except ImportError:
        print('Pillow not installed: docs/viewer/poster.jpg left as it was')

    readme_model()
    total = sum(r['tris'] for r in records)
    print('docs/viewer: %d pieces, %d triangles, model.json %d KB' % (len(records), total, os.path.getsize(os.path.join(OUT, 'model.json')) // 1024))


if __name__ == '__main__':
    main()
