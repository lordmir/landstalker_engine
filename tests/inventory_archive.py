"""Check an extract_assets ZIP with python3 tests/inventory_archive.py assets.zip."""

import csv
import struct
import sys
from zipfile import ZipFile


def check(archive):
    with ZipFile(archive) as assets:
        assert len(assets.read("entities/inventory.bin")) == 40
        assert len(assets.read("entities/equip_inventory.bin")) == 4 * 5
        for name, height in (("InvScreenTilemap", 19), ("InventoryTextBoxTilemap", 6)):
            data = assets.read(f"graphics/tilemaps/{name}.csv").decode()
            header, *rows = csv.reader(data.splitlines())
            assert int(header[1]) == 0x6B4, name
            assert len(rows) == height and all(len(row) == 40 for row in rows), name
        for name, size, depth in (("MenuCursor2BPP", 32, 2), ("ArrowGraphic2BPP", 16, 2),
                                  ("RightArrowGfx", 16, 4)):
            base = f"graphics/tilesets/{name}"
            assert assets.read(base + ".yaml")
            png = assets.read(base + ".png")
            # PNG IHDR width, height, bit depth and indexed colour type
            assert struct.unpack_from(">IIBB", png, 16) == (size, size, depth, 3), name
        for name in ("InvPalette1", "InvPalette2_GreyedOut", "InvItemPal", "StatusBarPal"):
            assert assets.read(f"graphics/palettes/{name}.yaml")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    for path in sys.argv[1:]:
        check(path)
        print(f"{path} passed")
