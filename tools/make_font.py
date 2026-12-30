#!/usr/bin/env python3
"""Generate the letters of the face, for the firmware and for the web page.

The source is Fredoka SemiBold (SIL Open Font License, see
firmware/components/expressions/fredoka/OFL.txt), as npm serves it:

    npm pack @fontsource/fredoka@6.0.0      # files/fredoka-latin-600-normal.woff2
    npm pack @fontsource/share-tech-mono@6.0.0
    npm pack @fontsource/roboto-slab@6.0.1
    npm pack @fontsource/cinzel@6.0.0
    npm pack @fontsource/josefin-sans@6.0.1
    npm pack @fontsource/barlow-condensed@6.0.1
    pip install pillow fonttools brotli
    python3 tools/make_font.py fredoka-latin-600-normal.woff2 share-tech-mono-latin-400-normal.woff2 \\
        roboto-slab-latin-800-normal.woff2 cinzel-latin-800-normal.woff2 \\
        josefin-sans-latin-700-normal.woff2 barlow-condensed-latin-600-normal.woff2

The second one is Share Tech Mono, of the technical clocks: same licence, in
share_tech_mono/OFL.txt. The third one is Roboto Slab, of the island: Apache License 2.0,
in roboto_slab/LICENSE.txt. The last three are Cinzel, Josefin Sans and Barlow Condensed, of
the county, the mosaic and the outbreak: SIL Open Font License, in cinzel/, josefin_sans/
and barlow_condensed/.

Every font LovyanGFX ships stops at 0x7E or 0x7F, so `á` came out as a box. These
cover 0x20-0xFF, which is all Spanish needs, and with 4 bits of coverage per pixel:
at this size a letter with hard edges is hard to read.

Commit the output. The firmware build does not run this.
"""
import io
import os
import sys

from fontTools import subset
from fontTools.ttLib import TTFont
from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "firmware", "components")
HEADER = os.path.join(ROOT, "expressions", "face_font.h")
MONO_HEADER = os.path.join(ROOT, "expressions", "mono_font.h")
SLAB_HEADER = os.path.join(ROOT, "expressions", "slab_font.h")
CINZEL_HEADER = os.path.join(ROOT, "expressions", "cinzel_font.h")
JOSEFIN_HEADER = os.path.join(ROOT, "expressions", "josefin_font.h")
BARLOW_HEADER = os.path.join(ROOT, "expressions", "barlow_font.h")
CINZEL_WEB = os.path.join(ROOT, "webui", "www", "cinzel.woff2")
JOSEFIN_WEB = os.path.join(ROOT, "webui", "www", "josefin.woff2")
BARLOW_WEB = os.path.join(ROOT, "webui", "www", "barlow.woff2")
SLAB_WEB = os.path.join(ROOT, "webui", "www", "slab.woff2")
MONO_WEB = os.path.join(ROOT, "webui", "www", "mono.woff2")
WEB = os.path.join(ROOT, "webui", "www", "clock.woff2")

LATIN = [chr(c) for c in range(0x20, 0x100)]
FACES = [("kSmall", 18, LATIN), ("kMedium", 23, LATIN), ("kLarge", 30, LATIN),
         ("kTime", 80, [chr(c) for c in range(0x30, 0x3B)]),
         ("kDigits", 110, [chr(c) for c in range(0x30, 0x3A)])]

MONO = [("kMonoTiny", 12, LATIN), ("kMono", 15, LATIN),
        ("kMonoHour", 40, [chr(c) for c in range(0x30, 0x3B)]),
        ("kMonoTime", 58, [chr(c) for c in range(0x30, 0x3B)])]

# Only what these clocks write: the date, the half of the day and what the buddy is doing.
WRITTEN = "0123456789: ABCDEFGIJLMNOPRSTUVYÁÉacdehnopsu"
SLAB = [("kSlabTiny", 12, [chr(c) for c in range(0x30, 0x69)], "0123456789:h"),
        ("kSlab", 15, [chr(c) for c in range(0x20, 0xCA)], WRITTEN),
        ("kSlabDigits", 30, [chr(c) for c in range(0x30, 0x3A)])]
WORDS = [chr(c) for c in range(0x20, 0xCA)]
CINZEL = [("kCinzel", 13, WORDS, WRITTEN), ("kCinzelTime", 37, [chr(c) for c in range(0x30, 0x3B)])]
JOSEFIN = [("kJosefin", 15, WORDS, WRITTEN)]
BARLOW = [("kBarlow", 18, WORDS, WRITTEN), ("kBarlowTime", 62, [chr(c) for c in range(0x30, 0x3B)])]


def face(ttf, name, size, chars, only=None):
    ttf.seek(0)
    font = ImageFont.truetype(ttf, size, layout_engine=ImageFont.Layout.BASIC)
    alpha, glyphs = bytearray(), []
    pad = size
    for ch in chars:
        if only and ch not in only:
            glyphs.append((len(alpha), 0, 0, 0, 0, 0, ch))
            continue
        img = Image.new("L", (size * 4, size * 4), 0)
        # "ls": the origin is the pen on the baseline, which dx and dy count from.
        ImageDraw.Draw(img).text((pad, pad * 2), ch, font=font, fill=255, anchor="ls")
        img = img.point(lambda v: (v + 8) // 17)
        box = None if 0x7F <= ord(ch) <= 0xA0 else img.getbbox()
        advance = 0 if 0x7F <= ord(ch) <= 0x9F else round(font.getlength(ch))
        if box is None:
            glyphs.append((len(alpha), 0, 0, advance, 0, 0, ch))
            continue
        x0, y0, x1, y1 = box
        glyphs.append((len(alpha), x1 - x0, y1 - y0, advance, x0 - pad, y0 - pad * 2, ch))
        levels = list(img.crop(box).tobytes())
        levels += [0] * (len(levels) % 2)
        alpha += bytes(a << 4 | b for a, b in zip(levels[::2], levels[1::2]))
    top = font.getbbox("H" if "H" in chars else "0", anchor="ls")[1]
    out = [f"inline constexpr uint8_t {name}Alpha[] = {{"]
    out += ["  " + " ".join(f"0x{b:02X}," for b in alpha[i:i + 16]) for i in range(0, len(alpha), 16)]
    out += ["};", f"inline constexpr Glyph {name}Glyphs[] = {{"]
    for *numbers, ch in glyphs:
        out.append("  {" + ", ".join(map(str, numbers)) + f"}},  // 0x{ord(ch):02X}")
    out += ["};", f"inline constexpr Face {name} = {{{name}Alpha, {name}Glyphs, 0x{ord(chars[0]):02X}, "
            f"0x{ord(chars[-1]):02X}, {-top}, {round(size * 1.18)}}};", ""]
    print(f"{name}: {size} px, {len(alpha)} B + {len(glyphs) * 12} B")
    return out


def header(path, source, credit, faces):
    font = TTFont(source)
    font.flavor = None
    ttf = io.BytesIO()
    font.save(ttf)
    lines = ["// GENERATED by tools/make_font.py -- do not edit by hand.", "//", *credit,
             "#pragma once", '#include "face_text.h"', "",
             "namespace buddy {", "namespace facetext {", ""]
    for each in faces:
        lines += face(ttf, *each)
    lines += ["}  // namespace facetext", "}  // namespace buddy", ""]
    with open(path, "w") as f:
        f.write("\n".join(lines))


def for_web(path, source, letters, name=None, ofl=True):
    options = subset.Options()
    options.flavor = "woff2"
    options.name_IDs = [0, 1, 2, 13, 14]
    font = subset.load_font(source, options)
    # The buddy serves this one by itself, so it says its licence. npm's does not.
    font["name"].setName("Licensed under the " + ("SIL Open Font License, Version 1.1" if ofl else "Apache License, Version 2.0"), 13, 3, 1, 0x409)
    font["name"].setName("https://openfontlicense.org" if ofl else "https://www.apache.org/licenses/LICENSE-2.0", 14, 3, 1, 0x409)
    if name:   # the licence keeps the original one for the original font
        font["name"].setName(name, 1, 3, 1, 0x409)
    cut = subset.Subsetter(options)
    cut.populate(text=letters)
    cut.subset(font)
    subset.save_font(font, path, options)
    print(f"{os.path.basename(path)}: {os.path.getsize(path)} B")


def main():
    header(HEADER, sys.argv[1],
           ["// Fredoka SemiBold. Copyright 2016 The Fredoka Project Authors",
            "// (https://github.com/hafontia/Fredoka-One). SIL Open Font License 1.1, in",
            "// fredoka/OFL.txt."], FACES)
    header(MONO_HEADER, sys.argv[2],
           ["// Share Tech Mono. Copyright (c) 2012, Carrois Type Design, Ralph du Carrois.",
            "// SIL Open Font License 1.1, in share_tech_mono/OFL.txt."], MONO)
    header(SLAB_HEADER, sys.argv[3],
           ["// Roboto Slab ExtraBold. Copyright 2018 The Roboto Slab Project Authors",
            "// (https://github.com/googlefonts/robotoslab). Apache License 2.0, in",
            "// roboto_slab/LICENSE.txt."], SLAB)
    header(CINZEL_HEADER, sys.argv[4],
           ["// Cinzel ExtraBold. Copyright 2020 The Cinzel Project Authors",
            "// (https://github.com/NDISCOVER/Cinzel). SIL Open Font License 1.1, in cinzel/OFL.txt."], CINZEL)
    header(JOSEFIN_HEADER, sys.argv[5],
           ["// Josefin Sans Bold. Copyright 2010 The Josefin Sans Project Authors",
            "// (https://github.com/ThomasJockin/JosefinSansFont-master). SIL Open Font License 1.1,",
            "// in josefin_sans/OFL.txt."], JOSEFIN)
    header(BARLOW_HEADER, sys.argv[6],
           ["// Barlow Condensed SemiBold. Copyright 2017 The Barlow Project Authors",
            "// (https://github.com/jpt/barlow). SIL Open Font License 1.1, in",
            "// barlow_condensed/OFL.txt."], BARLOW)

    # The previews of the clock: digits, and the letters of the days and the months.
    for_web(WEB, sys.argv[1], "0123456789: .abcdefghijlmnopqrstuváé")
    for_web(MONO_WEB, sys.argv[2], "".join(chr(c) for c in range(0x20, 0x7F)) + "ÁÉ", "Buddy Mono")
    for_web(SLAB_WEB, sys.argv[3], WRITTEN, ofl=False)
    for_web(CINZEL_WEB, sys.argv[4], WRITTEN, "Buddy Capitals")
    for_web(JOSEFIN_WEB, sys.argv[5], WRITTEN, "Buddy Mosaic")
    for_web(BARLOW_WEB, sys.argv[6], WRITTEN, "Buddy Condensed")


if __name__ == "__main__":
    main()
