#!/usr/bin/env python3
# Makes third_party/fonts/NotoSansKR/NotoSansKR-Regular-Subset.ttf: the game's and the menus' Korean text where the
# system has no Korean font the app can use (Android's has CFF outlines, iOS can't read the system's, a Linux may have
# none; runtime/hle/pl.c, runtime/ui/i18n.mm). Google Fonts' Noto Sans KR (SIL OFL 1.1, TrueType outlines) at weight
# 400, subset to every Hangul syllable and jamo and KS X 1001's symbols (no Hanja), plus Latin, punctuation, arrows,
# enclosed numbers, shapes and full-width forms. No layout tables or hinting. The same set (and file) as LAS Recomp's
# tools/make_cjk_fonts.py makes for Korean; it covers every character of the game's Korean text and runtime/ui/lang/ko.inc.
# usage: pip install fonttools; tools/make_kr_font.py <dir with NotoSansKR[wght].ttf from
#        https://github.com/google/fonts/tree/main/ofl/notosanskr>
import os
import sys

from fontTools import subset
from fontTools.ttLib import TTFont
from fontTools.varLib import instancer

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'third_party', 'fonts', 'NotoSansKR',
                   'NotoSansKR-Regular-Subset.ttf')


def ideograph(c):
    return 0x3400 <= c < 0xA000 or 0xF900 <= c < 0xFB00


chars = set()
for lo, hi in ((0x20, 0x7F), (0xA0, 0x180), (0x2000, 0x2070), (0x2190, 0x2200), (0x2460, 0x2500), (0x25A0, 0x2700),
               (0x3000, 0x3040), (0xFF00, 0xFFF0), (0x1100, 0x1200), (0x3130, 0x3190), (0xAC00, 0xD7A4)):
    chars.update(range(lo, hi))
for a in range(0xA1, 0xFF):  # KS X 1001 (EUC-KR) without its Hanja
    for b in list(range(0x40, 0x7F)) + list(range(0xA1, 0xFF)):
        try:
            chars.update(c for c in map(ord, bytes([a, b]).decode('euc_kr')) if not ideograph(c))
        except UnicodeDecodeError:
            pass

f = instancer.instantiateVariableFont(TTFont(os.path.join(sys.argv[1], 'NotoSansKR[wght].ttf')), {'wght': 400},
                                      updateFontNames=True)
o = subset.Options()
o.layout_features = []
o.hinting = False
o.name_IDs = ['*']
o.notdef_outline = True
o.drop_tables += ['GSUB', 'GPOS', 'GDEF', 'BASE', 'vhea', 'vmtx', 'VORG', 'STAT', 'DSIG']
s = subset.Subsetter(o)
s.populate(unicodes=chars)
s.subset(f)
f.recalcTimestamp = False  # (the source's date: the same font on every run)
f.save(OUT)
print(f'{OUT}: {f["maxp"].numGlyphs} glyphs, {os.path.getsize(OUT)} bytes')
