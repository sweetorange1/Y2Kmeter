"""Rebuild the OFL UI subsets using the upstream files documented in DisplayFonts.md.

Run py scripts/build_chinese_display_fonts.py <directory> with fontTools 4.65.0.
No network or system font installation is required. The outputs are checked in.
"""
import argparse
from hashlib import sha256
from pathlib import Path
from fontTools.fontBuilder import FontBuilder
from fontTools.pens.cu2quPen import Cu2QuPen
from fontTools.pens.recordingPen import DecomposingRecordingPen
from fontTools.pens.transformPen import TransformPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont

ROOT = Path(__file__).resolve().parents[1]
SOURCES = {
    'Condensed': ('ZCOOLQingKeHuangYou-Regular.ttf',
                  '54f0c0df4308cd74cd0f2fd3494ae054dbc4a1fd6fa7d71f4807eb4cdd8b4136'),
    'Round': ('ResourceHanRoundedCN-Medium.ttf',
              'b2ec1727fbc04b70255db6cb71be0eca3b7a7167ef11655059c5576cc920143f'),
    'Tech': ('GlowSansSC-Extended-Medium.otf',
             '41a22a4973699a40f0bc90f37ea62cdca58a9a791c68f6726b39cc12dfb55951'),
}


def alphabet():
    chars = set(range(32, 127))
    # Retain less frequent characters shipped in prior UI builds and preset names.
    chars.update(map(ord, '邀灣磨释港材译拒澳艺藝牆'))
    for locale in ('zh-CN', 'zh-TW'):
        lines = (ROOT / 'i18n' / (locale + '.lang')).read_text(encoding='utf-8-sig').splitlines()
        for line in lines:
            if line.lstrip().startswith('"'):
                chars.update(map(ord, line.partition('=')[2]))
    return sorted(chars)


def load(directory, name):
    filename, digest = SOURCES[name]
    path = directory / filename
    if sha256(path.read_bytes()).hexdigest() != digest:
        raise ValueError('Unexpected upstream font: ' + filename)
    return TTFont(path)


def outline(glyphs, key, tech, narrow):
    # All inputs have a 1000-unit em. Preserve each native advance. When
    # filling a gap in the condensed font, match its 765-unit ideograph cell.
    rec = DecomposingRecordingPen(glyphs)
    glyphs[key].draw(rec)
    pen = TTGlyphPen(None)
    dest = pen
    width = glyphs[key].width
    if tech or narrow:
        curve = Cu2QuPen(pen, max_err=0.65, reverse_direction=True)
        if narrow:
            width = round(width * 765 / 1100)
            transform = (0.65, 0, 0, 1, (width - glyphs[key].width * 0.65) / 2, -12)
        else:
            # Forward lean around the optical middle. Allow for the overhang
            # inside the original wide cell instead of skewing UI rectangles.
            transform = (0.955, 0, 0.155, 1, 0.0225 * width - 55, 0)
        dest = TransformPen(curve, transform)
    rec.replay(dest)
    glyph = pen.glyph()
    glyph.recalcBounds(None)
    return glyph, (width, glyph.xMin)


def build(directory, face, tech_font, chars):
    font = tech_font if face == 'Tech' else load(directory, face)
    condensed = face == 'Condensed'
    primary, extra = font.getBestCmap(), tech_font.getBestCmap()
    originals, fillers = font.getGlyphSet(), tech_font.getGlyphSet()
    glyphs, metrics, cmap = {}, {}, {}
    glyphs['.notdef'], metrics['.notdef'] = outline(originals, '.notdef', face == 'Tech', False)
    supplement = 0
    for code in chars:
        missing = code not in primary
        if missing and not (condensed and code in extra):
            if 0x3400 <= code <= 0x9fff or 32 <= code <= 126:
                raise ValueError(f'{face} missing U+{code:04X}')
            continue  # JUCE handles icons and other scripts separately.
        name = cmap[code] = f'uni{code:04X}'
        src, mapping = (fillers, extra) if missing else (originals, primary)
        glyphs[name], metrics[name] = outline(src, mapping[code], face == 'Tech', missing)
        supplement += int(missing)

    family = 'Y2KMeter' + face
    builder = FontBuilder(1000, isTTF=True)
    builder.setupGlyphOrder(list(glyphs))
    builder.setupCharacterMap(cmap)
    builder.setupGlyf(glyphs)
    builder.setupHorizontalMetrics(metrics)
    hhea = font['hhea']
    builder.setupHorizontalHeader(ascent=hhea.ascent, descent=hhea.descent)
    copyright_text = font['name'].getDebugName(0)
    if condensed:
        copyright_text += ' / ' + tech_font['name'].getDebugName(0)
    if condensed or face == 'Tech':
        copyright_text += ' / Copyright (c) 2020, Celestial Phineas'
    builder.setupNameTable(dict(familyName=family, styleName='Regular', fullName=family,
                                psName=family, uniqueFontIdentifier=family + '-1.1',
                                version='Version 1.100', copyright=copyright_text,
                                description='Modified UI subset for Y2K Meter. See DisplayFonts.md.',
                                licenseDescription=font['name'].getDebugName(13),
                                licenseInfoURL='https://openfontlicense.org/'))
    builder.setupOS2(sTypoAscender=880, sTypoDescender=-120, sTypoLineGap=0,
                     usWinAscent=max(880, max(g.yMax for g in glyphs.values())),
                     usWinDescent=max(120, -min(g.yMin for g in glyphs.values())),
                     usWeightClass=font['OS/2'].usWeightClass, fsType=0)
    builder.setupPost(keepGlyphNames=False)
    builder.font['head'].fontRevision = 1.1
    builder.font['head'].created = builder.font['head'].modified = 3800000000
    builder.font.recalcTimestamp = False
    builder.save(ROOT / 'ttf' / 'skin' / (family + '.ttf'))
    print(f'{family}  {len(cmap)} codepoints, {supplement} supplementary glyphs')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    args = parser.parse_args()
    glow = load(args.source, 'Tech')
    for kind in SOURCES:
        build(args.source, kind, glow, alphabet())
