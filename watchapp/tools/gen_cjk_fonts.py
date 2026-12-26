#!/usr/bin/env python3
"""Makes the Chinese and Japanese fonts in resources/fonts.

Each holds the characters its language uses in src/c/text.h and src/pkjs/i18n.js, from
Noto Sans SC or JP, and ASCII from PT Sans Narrow: narrower, and on the same baseline as
the watch's own fonts. All are under the SIL Open Font License; the result has a name of
its own because "PT Sans" is a reserved one.

    pip install fonttools
    python3 tools/gen_cjk_fonts.py DIR

DIR holds NotoSansSC-Regular.ttf, NotoSansSC-Bold.ttf and the same two for JP: static
TrueType files, as in the npm packages @expo-google-fonts/noto-sans-sc and -jp.
"""
import io
import os
import re
import sys

from fontTools import merge, subset
from fontTools.ttLib import TTFont
from fontTools.ttLib.scaleUpem import scale_upem

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
FONTS = os.path.join(ROOT, 'resources', 'fonts')
ASCII = ''.join(chr(c) for c in range(0x20, 0x7f))
# language: its place in a row of text.h, its name in i18n.js, its source
LANGUAGES = {'zh': (6, 'ZH', 'SC'), 'ja': (7, 'JA', 'JP')}


def used(column, name):
    with open(os.path.join(ROOT, 'src', 'c', 'text.h'), encoding='utf-8') as f:
        rows = re.findall(r'X\(T_\w+,((?:[^"\n]|\\\n|"[^"]*")*?)\) ?\\?\n', f.read())
    text = ''.join(re.findall(r'"([^"]*)"', row)[column - 1] for row in rows)
    with open(os.path.join(ROOT, 'src', 'pkjs', 'i18n.js'), encoding='utf-8') as f:
        text += re.search(r'STATUS\[%s\] = \{(.*?)\n\};' % name, f.read(), re.S).group(1)
    return ''.join(sorted(set(c for c in text if ord(c) > 0x7e)))


def cut(path, text):
    options = subset.Options()
    options.layout_features = []
    options.hinting = False
    options.notdef_outline = True
    options.drop_tables += ['GSUB', 'GPOS', 'GDEF', 'vhea', 'vmtx', 'VORG', 'BASE', 'STAT', 'kern', 'gasp', 'DSIG']
    font = TTFont(path)
    s = subset.Subsetter(options)
    s.populate(text=text)
    s.subset(font)
    scale_upem(font, 1000)
    out = io.BytesIO()
    font.save(out)
    out.seek(0)
    return out


def main(source):
    for language, (column, name, region) in LANGUAGES.items():
        text = used(column, name)
        for weight in ('Regular', 'Bold'):
            # PT Sans Narrow first: the merged font keeps the first one's line height.
            font = merge.Merger().merge([
                cut(os.path.join(FONTS, 'PTSansNarrow-%s.ttf' % weight), ASCII),
                cut(os.path.join(source, 'NotoSans%s-%s.ttf' % (region, weight)), text)])
            pt = TTFont(os.path.join(FONTS, 'PTSansNarrow-%s.ttf' % weight))
            for key in ('ascent', 'descent', 'lineGap'):
                setattr(font['hhea'], key, round(getattr(pt['hhea'], key) * 1000 / pt['head'].unitsPerEm))
            family = 'Pebblescout ' + language.upper()
            for record in list(font['name'].names):
                if record.nameID not in (0, 13, 14):
                    font['name'].removeNames(nameID=record.nameID)
            for number, value in ((1, family), (2, weight), (4, family + ' ' + weight),
                                  (6, 'Pebblescout-%s-%s' % (language, weight))):
                font['name'].setName(value, number, 3, 1, 0x409)
            out = os.path.join(FONTS, 'Pebblescout-%s-%s.ttf' % (language, weight))
            font.save(out)
            print(os.path.basename(out), len(text), 'characters,', os.path.getsize(out), 'bytes')


if __name__ == '__main__':
    main(sys.argv[1])
