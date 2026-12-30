"""Build the standalone Labyrinth map designer from an extract_assets archive."""
import argparse
import json
from pathlib import Path
from zipfile import ZipFile

from inspect_rooms import load
from design_blocks import block_assets


def reference_planes(data, room):
    """Expand the example’s block grids onto the inspector’s staggered tile lattice."""
    blocks = [block for name in room["sets"] for block in data["sets"][name]]
    rows = len(room["fg"]) + len(room["fg"][0])
    planes = {}
    for layer in ("bg", "fg"):
        plane = [[""] * (2 * rows) for _ in range(rows)]
        for y, row in enumerate(room[layer]):
            for x, block in enumerate(row):
                if not block:
                    continue
                u = 2 * (x - y + len(room["fg"]) - 1 + (layer == "bg"))
                for i, word in enumerate(blocks[block]):
                    plane[x+y+i//2][u+i%2] = word.upper()
        planes[layer] = plane
    return dict(planes=planes, offset=room["offset"], rows=len(room["fg"]))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("-o", "--output", type=Path, default=Path("designer.html"))
    args = parser.parse_args()
    template = Path(__file__).with_name("designer.html")
    script = template.with_name("design.js")
    if args.output.resolve() in (args.archive.resolve(), template.resolve(), script.resolve()):
        parser.error("Choose a separate output file")
    with ZipFile(args.archive) as archive:
        data = load(archive, 356)
        assets = block_assets(archive, data)
    if data["tileset"] != "Tileset17":
        parser.error("Room 356 must use the Labyrinth tileset (Tileset17)")
    room = next(r for r in data["rooms"] if r["id"] == 356)
    assets.update(example=room["height"],
                  reference=reference_planes(data, room),
                  walls=json.loads(template.with_name("wall_rules.json").read_text()))
    html = template.read_text().replace("/*MODEL*/", script.read_text() + "\n" + script.with_name("engine_export.js").read_text()
                                        + "\n" + script.with_name("generate_walls.js").read_text()
                                        + "\n" + script.with_name("overlap.js").read_text()
                                        + "\n" + script.with_name("blocks.js").read_text())
    args.output.write_text(html.replace("/*ASSETS*/", json.dumps(assets)), encoding="utf-8")
    print(args.output)


if __name__ == "__main__":
    main()
