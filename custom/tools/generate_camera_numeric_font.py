"""Derive the speed editor's optical-spacing digits from the bundled OFL font.

Usage: python generate_camera_numeric_font.py source.ttf output.ttf
Requires fontTools; this asset maintenance tool is not part of the build.
"""
import argparse
import hashlib

from fontTools import subset
from fontTools.ttLib import TTFont


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source")
    parser.add_argument("output")
    args = parser.parse_args()
    font = TTFont(args.source, recalcTimestamp=False)
    options = subset.Options()
    options.name_IDs = ["*"]
    options.name_languages = ["*"]
    options.name_legacy = True
    options.notdef_glyph = True
    options.notdef_outline = True
    options.layout_features = []
    subsetter = subset.Subsetter(options=options)
    subsetter.populate(text="0123456789 ")
    subsetter.subset(font)
    # Preserve the outlines and weight; give every digit equal side bearings.
    # The advance follows its ink width, so narrow digits do not create a gap.
    margin = round(font["head"].unitsPerEm * 0.05)
    cmap = font.getBestCmap()
    for digit in "0123456789":
        name = cmap[ord(digit)]
        glyph = font["glyf"][name]
        glyph.recalcBounds(font["glyf"])
        ink_width = glyph.xMax - glyph.xMin
        assert not glyph.isComposite(), "The bundled source uses simple digit outlines"
        glyph.coordinates.translate((margin - glyph.xMin, 0))
        glyph.recalcBounds(font["glyf"])
        font["hmtx"][name] = (ink_width + margin * 2, margin)
    names = {1: "QGC Camera Numeric", 2: "SemiBold", 3: "QGC Camera Numeric SemiBold 1.0",
             4: "QGC Camera Numeric SemiBold", 6: "QGCCameraNumeric-SemiBold",
             16: "QGC Camera Numeric", 17: "SemiBold"}
    for record in font["name"].names:
        if record.nameID in names:
            record.string = names[record.nameID].encode(record.getEncoding())
    for name_id, value in names.items():
        font["name"].setName(value, name_id, 3, 1, 0x409)
    font.save(args.output)
    with open(args.output, "rb") as stream:
        data = stream.read()
    print(f"{len(data)} bytes; SHA256 {hashlib.sha256(data).hexdigest()}")


if __name__ == "__main__":
    main()
