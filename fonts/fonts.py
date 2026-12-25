#!/usr/bin/env python3
#
# SPDX-License-Identifier: Apache-2.0
#
"""Makes JetBrains Mono and the blob emojis the default fonts of a build.

  fonts.py font FONT OUTPUT         prepares JetBrains Mono for Android
  fonts.py customize XML INSTALLED  adds the fonts to fonts_customization.xml,
                                    which the interface and apps use
  fonts.py legacy XML INSTALLED     adds the fonts to the old fonts.xml, which
                                    browsers use
"""

import os
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

UPRIGHT = 'JetBrainsMono.ttf'
ITALIC = 'JetBrainsMono-Italic.ttf'
EMOJI = 'Blobmoji.ttf'
STYLES = (('normal', UPRIGHT), ('italic', ITALIC))
MIN_WEIGHT, MAX_WEIGHT = 100, 800

# JetBrains Mono becomes the default for both
FAMILIES = ('sans-serif', 'monospace')

# Sizes of Roboto, relative to the font size. All other fonts of Android have
# the same line height and layouts expect it, but the lines of JetBrains Mono
# are 13 % higher. Its small letters are 4 % higher, which makes texts wider.
ASCENT, DESCENT = 0.927734, 0.244141
TOP, BOTTOM = 1.056152, 0.270996
X_HEIGHT = 0.52832

# JetBrains Mono has a black and white one of this emoji
HIGH_VOLTAGE = 0x26A1


def prepare_font(source: Path, target: Path) -> None:
    from fontTools.ttLib import TTFont  # The build has it, see Android.bp

    font = TTFont(source, recalcBBoxes=False, recalcTimestamp=False)
    head, hhea, os2 = font['head'], font['hhea'], font['OS/2']
    head.unitsPerEm = round(os2.sxHeight / X_HEIGHT)
    ascent, descent, top, bottom = (
        round(value * head.unitsPerEm)
        for value in (ASCENT, DESCENT, TOP, BOTTOM)
    )
    head.yMax, head.yMin = top, -bottom
    hhea.ascent, hhea.descent, hhea.lineGap = ascent, -descent, 0
    os2.sTypoAscender, os2.sTypoDescender = ascent, -descent
    os2.sTypoLineGap = 0
    os2.usWinAscent, os2.usWinDescent = top, bottom
    for table in font['cmap'].tables:
        table.cmap.pop(HIGH_VOLTAGE, None)
    font.save(target)


def add_font(family: ET.Element, file: str, **attributes: str) -> ET.Element:
    font = ET.SubElement(family, 'font', attributes)
    font.text = file
    return font


def set_weight(font: ET.Element, weight: float) -> None:
    weight = min(max(weight, MIN_WEIGHT), MAX_WEIGHT)
    ET.SubElement(font, 'axis', {'tag': 'wght', 'stylevalue': f'{weight:g}'})


def customize(path: Path) -> ET.Element:
    """Replaces the fonts of the interface and the default fonts.

    A family replaces the one with the same name in font_fallback.xml. Roboto
    stays the first fallback, followed by all others, so characters that
    JetBrains Mono does not have look as before. The same goes for emojis.
    """
    root = ET.parse(path).getroot()
    if root.tag != 'fonts-modification':
        raise ValueError(f'{path} is no customization of fonts')

    new_families = 'family[@customizationType="new-named-family"]'
    for font in root.iterfind(f'{new_families}/font'):
        weight = float(font.get('weight', 400))
        for axis in list(font):
            if axis.get('tag') == 'wght':
                weight = float(axis.get('stylevalue'))
            font.remove(axis)
        font.text = dict(STYLES)[font.get('style', 'normal')]
        set_weight(font, weight)

    for name in FAMILIES:
        if root.find(f'family[@name="{name}"]') is not None:
            raise ValueError(f'{path} already has the family {name}')
        family = ET.SubElement(
            root,
            'family',
            {'customizationType': 'new-named-family', 'name': name},
        )
        for style, file in STYLES:
            add_font(family, file, supportedAxes='wght', style=style)

    emoji = ET.SubElement(
        root,
        'family',
        {
            'customizationType': 'new-locale-family',
            'operation': 'prepend',
            'lang': 'und-Zsye',
        },
    )
    add_font(emoji, EMOJI, weight='400', style='normal')
    return root


def legacy(path: Path) -> ET.Element:
    """Does the same for fonts.xml.

    It knows no other folder than /system/fonts and no fonts with all weights in
    one, and Chromium only falls back to families without a name.
    """
    root = ET.parse(path).getroot()
    sans_serif = root.find('family[@name="sans-serif"]')
    if root.tag != 'familyset' or sans_serif is None:
        raise ValueError(f'{path} is no list of fonts')
    roboto = ET.Element('family')
    roboto.extend(sans_serif)

    for name in FAMILIES:
        family = root.find(f'family[@name="{name}"]')
        family[:] = []
        for weight in range(100, 1000, 100):
            for style, file in STYLES:
                font = add_font(
                    family,
                    f'../../product/fonts/{file}',
                    weight=str(weight),
                    style=style,
                )
                set_weight(font, weight)

    emoji = ET.Element('family', {'lang': 'und-Zsye'})
    file = f'../../product/fonts/{EMOJI}'
    add_font(emoji, file, weight='400', style='normal')

    items = list(root)
    first_emoji = items.index(root.find('family[@lang="und-Zsye"]'))
    first_fallback = next(
        i
        for i, item in enumerate(items)
        if item.tag == 'family' and 'name' not in item.attrib
    )
    root.insert(first_emoji, emoji)
    root.insert(first_fallback, roboto)
    return root


def install(root: ET.Element, path: Path) -> None:
    """Replaces an installed file.

    It keeps its time. Otherwise, the build would see a change every time.
    """
    ET.indent(root, '    ')
    time = path.stat().st_mtime_ns
    part = path.with_name(path.name + '.part')
    ET.ElementTree(root).write(part, encoding='utf-8', xml_declaration=True)
    part.chmod(0o644)
    os.utime(part, ns=(time, time))
    part.replace(path)


def main() -> None:
    command, source, target = sys.argv[1], Path(sys.argv[2]), Path(sys.argv[3])
    if command == 'font':
        prepare_font(source, target)
    elif command == 'customize':
        install(customize(source), target)
    elif command == 'legacy':
        install(legacy(source), target)
    else:
        sys.exit(f'Unknown command {command}')


if __name__ == '__main__':
    main()
