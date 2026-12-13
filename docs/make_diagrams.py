#!/usr/bin/env python3
"""Draws docs/wiring.svg and docs/xiao_pins.svg.  Run:  python3 docs/make_diagrams.py"""
import os

HERE = os.path.dirname(os.path.abspath(__file__))
RED, BLK, BLU, AMB, VIO = '#D5352B', '#1F2630', '#2A6BD6', '#C98300', '#7A3FC4'
INK, MUTED, BOX, LINE, PCB, PAD = '#17202B', '#586474', '#F3F5F8', '#C5CDD8', '#20242A', '#C9A227'
FONT = 'system-ui, -apple-system, Segoe UI, Helvetica, Arial, sans-serif'


class Svg:
    def __init__(self, w, h, title):
        self.w, self.h = w, h
        self.out = [f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}" font-family="{FONT}">',
                    f'<title>{title}</title>',
                    f'<rect x="1" y="1" width="{w - 2}" height="{h - 2}" rx="14" fill="#FFFFFF" stroke="{LINE}"/>']

    def add(self, s):
        self.out.append(s)

    def text(self, x, y, t, anchor='start', size=12, fill=INK, weight='400'):
        self.add(f'<text x="{x}" y="{y}" text-anchor="{anchor}" font-size="{size}" font-weight="{weight}" fill="{fill}">{t}</text>')

    def wire(self, pts, c, w=3):
        p = ' '.join(f'{x},{y}' for x, y in pts)
        self.add(f'<polyline points="{p}" fill="none" stroke="{c}" stroke-width="{w}" stroke-linejoin="round" stroke-linecap="round"/>')

    def dot(self, x, y, c, r=4.5, ring=None):
        edge = f' stroke="{ring}" stroke-width="1.5"' if ring else ''
        self.add(f'<circle cx="{x}" cy="{y}" r="{r}" fill="{c}"{edge}/>')

    def box(self, x, y, w, h, title, sub=None, ty=24):
        self.add(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="8" fill="{BOX}" stroke="{INK}" stroke-width="1.5"/>')
        self.text(x + w / 2, y + ty, title, 'middle', 16, INK, '600')
        if sub:
            self.text(x + w / 2, y + ty + 18, sub, 'middle', 12, MUTED)

    def save(self, name):
        with open(os.path.join(HERE, name), 'w') as f:
            f.write('\n'.join(self.out + ['</svg>']) + '\n')
        print('docs/' + name)


def wiring():
    s = Svg(980, 556, 'Wiring: six XIAO nodes share four wires to the Tab5 Port A; the GPS receiver needs two wires')
    s.box(24, 40, 176, 300, 'M5Stack Tab5', 'Port A (red Grove socket)')
    for name, y, c in [('5V', 110, RED), ('GND', 150, BLK), ('SDA  G53', 190, BLU), ('SCL  G54', 230, AMB)]:
        s.text(190, y + 4, name, 'end', 13, INK, '600')
        s.wire([(200, y), (940, y)], c)
    s.text(940, 94, 'four shared wires: a splitter board or stripboard at the centre', 'end', 12, MUTED)

    x0, step, bw, by = 250, 118, 100, 318
    pins = [('5V', RED, 110), ('GND', BLK, 150), ('SDA', BLU, 190), ('SCL', AMB, 230)]
    for i in range(6):
        x = x0 + i * step
        s.box(x, by, bw, 62, f'XIAO  id {i}', None, 46)
        for k, (name, c, yb) in enumerate(pins):
            px = x + 14 + k * 24
            s.wire([(px, by), (px, yb)], c, 2.5)
            s.dot(px, yb, c)
            s.text(px, by + 15, name, 'middle', 10, MUTED)
        cx = x + bw / 2
        s.wire([(cx, by + 62), (cx, by + 100)], INK, 2)
        s.add(f'<polygon points="{cx - 26},{by + 100} {cx + 26},{by + 100} {cx + 15},{by + 160} {cx - 15},{by + 160}" fill="#1E7D45" stroke="{INK}" stroke-width="1"/>')
        for k, hw in enumerate((21, 17, 14)):
            s.add(f'<rect x="{cx - hw}" y="{by + 110 + k * 16}" width="{2 * hw}" height="5" fill="#D8DCE0"/>')
        s.text(cx, by + 178, f'antenna {i}', 'middle', 12, INK)

    s.box(24, 426, 176, 66, 'GPS / RTK receiver', 'optional, 3.3 V serial')
    s.wire([(64, 340), (64, 426)], VIO)
    s.wire([(150, 340), (150, 426)], BLK)
    s.text(72, 372, 'TX to any', 'start', 11.5, MUTED)
    s.text(72, 386, 'listed pin', 'start', 11.5, MUTED)
    s.text(156, 400, 'GND', 'start', 11.5, MUTED)
    s.text(112, 326, 'M5-Bus header', 'middle', 12, MUTED)
    s.text(940, 518, 'On the XIAO, SDA and SCL are D4 and D5, or D10 and D8 with the one-edge option.', 'end', 12, MUTED)
    s.text(940, 536, 'Each XIAO sits between two antennas and serves the one clockwise-before it, through a U.FL to SMA lead.', 'end', 12, MUTED)
    s.save('wiring.svg')


def xiao_pins():
    """Top view of a XIAO, USB socket up, for the two ways of wiring it."""
    s = Svg(860, 430, 'Which XIAO pads to use: standard wiring (D4, D5) and one-edge wiring (D10, D8)')
    left = ['D0', 'D1', 'D2', 'D3', 'D4', 'D5', 'D6']
    right = ['5V', 'GND', '3V3', 'D10', 'D9', 'D8', 'D7']
    options = [
        ('Standard', 'no extra flag', {'5V': ('5V', RED), 'GND': ('GND', BLK), 'D4': ('SDA', BLU), 'D5': ('SCL', AMB)}),
        ('One edge', 'build with -DSAME_SIDE_WIRING', {'5V': ('5V', RED), 'GND': ('GND', BLK), 'D10': ('SDA', BLU), 'D8': ('SCL', AMB)}),
    ]
    bw, bh, top, pitch = 150, 232, 96, 30
    for n, (name, flag, used) in enumerate(options):
        cx = 215 + n * 430
        x = cx - bw / 2
        s.text(cx, 40, name, 'middle', 18, INK, '600')
        s.text(cx, 60, flag, 'middle', 12.5, MUTED)
        s.add(f'<rect x="{x}" y="{top}" width="{bw}" height="{bh}" rx="12" fill="{PCB}"/>')
        s.add(f'<rect x="{cx - 28}" y="{top - 14}" width="56" height="44" rx="6" fill="#C9CDD2" stroke="{INK}"/>')
        s.text(cx, top + 12, 'USB', 'middle', 11, INK, '600')
        s.add(f'<rect x="{cx - 36}" y="{top + 78}" width="72" height="70" rx="4" fill="#C9CDD2"/>')
        s.add(f'<circle cx="{x + 56}" cy="{top + bh - 22}" r="7" fill="{PAD}"/>')
        s.text(x + 68, top + bh - 18, 'antenna', 'start', 10.5, '#C9CDD2')
        for side, names in (('L', left), ('R', right)):
            for k, pin in enumerate(names):
                py = top + 34 + k * pitch
                px = x if side == 'L' else x + bw
                out = -1 if side == 'L' else 1
                if pin in used:
                    label, c = used[pin]
                    s.wire([(px, py), (px + out * 64, py)], c, 3.5)
                    s.dot(px, py, c, 7, '#FFFFFF')
                    s.text(px + out * 72, py + 4, f'{label}', 'end' if side == 'L' else 'start', 13, INK, '600')
                    s.text(px - out * 14, py + 4, pin, 'start' if side == 'L' else 'end', 11.5, '#FFFFFF', '600')
                else:
                    s.dot(px, py, PAD, 6)
                    s.text(px - out * 14, py + 4, pin, 'start' if side == 'L' else 'end', 11.5, '#9AA4B2')
    s.text(430, 372, 'Seen from above, with the USB socket at the top. The pad order is the same on the XIAO C3, S3 and C6.', 'middle', 12.5, MUTED)
    s.text(430, 394, 'One edge: leave 3V3 and D9 empty. D9 is the BOOT pin on the C3, so it must not carry a bus line.', 'middle', 12.5, MUTED)
    s.save('xiao_pins.svg')


if __name__ == '__main__':
    wiring()
    xiao_pins()
