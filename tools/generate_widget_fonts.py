#!/usr/bin/env python3
"""Generate fitted widget button fonts / Шрифты кнопок виджетов по размеру."""
import argparse
from generate_setup_font import ROOT, generate

p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--check', action='store_true')
a = p.parse_args()
out = ROOT / 'components/usc_ui/src/widget_fonts.cpp'
value = generate(sizes=(40, 48, 56, 64, 72, 80, 96, 112, 144, 192),
                 prefix='usc_widget_font_', generator='tools/generate_widget_fonts.py',
                 character_sets={size: list(range(48, 58)) for size in (144, 192)})
if a.check:
    if not out.exists() or out.read_text() != value:
        raise SystemExit('widget_fonts.cpp is stale')
else:
    out.write_text(value)
