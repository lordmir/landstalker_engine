"""Combine an extracted engine archive and a designer overlay in a new ZIP."""
import argparse
from zipfile import ZipFile, ZIP_DEFLATED

EXPECTED = {
    "rooms/Room240.yaml",
    "graphics/tilesets/LabDesign.png",
    "graphics/tilesets/LabDesign.yaml",
    "graphics/blocksets/LabPrimary.csv",
    "graphics/blocksets/LabSecondary.csv",
    *(f"rooms/maps/LabDesign/{plane}.csv" for plane in ("background", "foreground", "heightmap")),
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("assets")
    parser.add_argument("overlay")
    parser.add_argument("output", help="new archive path (must not exist)")
    args = parser.parse_args()
    with ZipFile(args.assets) as base, ZipFile(args.overlay) as overlay:
        if set(overlay.namelist()) != EXPECTED or "rooms/Room240.yaml" not in base.namelist():
            parser.error("Expected an engine asset ZIP followed by a designer CSV ZIP")
        with ZipFile(args.output, "x", ZIP_DEFLATED) as out:
            for entry in base.infolist():
                if entry.filename not in EXPECTED:
                    out.writestr(entry.filename, base.read(entry))
            for path in sorted(EXPECTED):
                out.writestr(path, overlay.read(path))


if __name__ == "__main__":
    main()
