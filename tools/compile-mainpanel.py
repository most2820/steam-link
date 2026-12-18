#!/usr/bin/env python3
"""Embed raw RGBA main-panel icons as a C table: compile-mainpanel.py SRCDIR OUTDIR."""
import sys
from pathlib import Path

ICONS = [
    ('play_button', 120, 120),
    ('settings_button', 96, 96),
    ('settings_button_hover', 96, 96),
    ('help_button', 96, 96),
    ('help_button_hover', 96, 96),
    ('computer_simple', 81, 64),
    ('game_controller_simple', 80, 56),
    ('steam_controller_simple', 80, 56),
    ('network_icon', 71, 55),
    ('status_ready', 48, 48),
]


def main() -> int:
    if len(sys.argv) != 3:
        print('usage: compile-mainpanel.py SRCDIR OUTDIR', file=sys.stderr)
        return 2
    source, output = Path(sys.argv[1]), Path(sys.argv[2])
    output.mkdir(parents=True, exist_ok=True)
    lines = ['/* Generated from resources/mainpanel. Do not edit. */',
             '#include "mainpanel_assets.h"', '']
    entries = []
    for index, (name, width, height) in enumerate(ICONS):
        data = (source / (name + '.rgba')).read_bytes()
        expected = width * height * 4
        if len(data) != expected:
            raise ValueError(f'{name}: expected {expected} bytes, got {len(data)}')
        symbol = f'nsl_mp_{name}'
        body = ','.join(str(b) for b in data)
        lines.append(f'static const unsigned char {symbol}[] = {{{body}}};')
        entries.append(f'    [{index}] = {{{symbol}, sizeof({symbol}), {width}, {height}}},')
    lines.append('')
    lines.append('const sl_mp_asset nsl_mainpanel_icons[SL_MP_COUNT] = {')
    lines.extend(entries)
    lines.append('};')
    (output / 'mainpanel_icons.c').write_text('\n'.join(lines) + '\n')
    return 0


if __name__ == '__main__':
    sys.exit(main())
