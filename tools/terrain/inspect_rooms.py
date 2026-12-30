"""Build an offline terrain inspector from an extract_assets ZIP."""
import argparse
import base64
import json
import re
from io import BytesIO
from pathlib import Path
from zipfile import ZipFile

import yaml
from PIL import Image


def grid(archive, name):
    return [[int(value, 16) for value in row.split(",")]
            for row in archive.read(name).decode().splitlines()]


def load(archive, start):
    def metadata(path):
        return yaml.load(archive.read(path + ".yaml"), Loader=getattr(yaml, "CSafeLoader", yaml.SafeLoader))

    def room(index):
        name = f"Room{index:03}"
        return metadata("rooms/" + name)[name]

    tileset = room(start)["tileset"]
    with Image.open(BytesIO(archive.read(f"graphics/tilesets/{tileset}.png"))) as image:
        if image.mode != "P":
            raise ValueError("Expected an indexed tileset")
        pixels = b"".join(image.crop((x, y, x+8, y+8)).tobytes()
                          for y in range(0, image.height, 8)
                          for x in range(0, image.width, 8))

    sets = {}
    rooms = []
    for path in sorted(archive.namelist()):
        match = re.fullmatch(r"rooms/Room(\d+).yaml", path)
        if not match:
            continue
        index = int(match[1])
        info = room(index)
        if info["tileset"] != tileset:
            continue
        names = [info[key] for key in ("pri_blockset", "sec_blockset")]
        for name in names:
            if name not in sets:
                rows = archive.read(f"graphics/blocksets/{name}.csv").decode().splitlines()
                sets[name] = [[word.strip() for word in row.split(",")] for row in rows]
        folder = "rooms/maps/" + info["map"] + "/"
        offset, *height = grid(archive, folder + "heightmap.csv")
        colours = metadata("graphics/palettes/" + info["room_palette"])["colours"]
        # The engine appends the original room's warps to a variant's.
        warps = list(info.get("warps", []))
        variants = info.get("flags", {}).get("room_transitions", [])
        original = next((t["destination"] for t in reversed(variants) if not t["on_flag_set"]), None)
        if original and original != f"Room{index:03}":
            warps.extend(metadata("rooms/" + original)[original].get("warps", []))
        rooms.append(dict(id=index, label=info["display_name"], map=info["map"],
                          sets=names, doors=info.get("doors", []), warps=warps,
                          palette=["#000000", "#D8D8D8", *colours, "#000000"],
                          offset=offset, height=height, fg=grid(archive, folder+"foreground.csv"),
                          bg=grid(archive, folder+"background.csv")))
    return dict(tileset=tileset, start=start, rooms=rooms, sets=sets,
                pixels=base64.b64encode(pixels).decode())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("--room", type=int, default=355, help="Starting room and tileset")
    parser.add_argument("-o", "--output", type=Path, default=Path("terrain.html"))
    parser.add_argument("--vertex", type=int, nargs=2, metavar=("X", "Y"),
                        help="Open the boundary comparison at this heightmap vertex")
    parser.add_argument("--regions", action="store_true", help="Show the terrain region overlay on startup")
    args = parser.parse_args()
    with ZipFile(args.archive) as archive:
        data = load(archive, args.room)
    data["vertex"] = args.vertex
    data["regions"] = args.regions
    template = Path(__file__).with_name("terrain.html").read_text()
    scripts = [Path(__file__).with_name(name + ".js") for name in ("materials", "structures", "edges", "regions")]
    for script in scripts:
        template = template.replace("/*" + script.stem.upper() + "*/", script.read_text())
    inputs = [args.archive, Path(__file__).with_name("terrain.html"), *scripts]
    if args.output.resolve() in {path.resolve() for path in inputs}:
        parser.error("Choose an output separate from the archive and template")
    payload = json.dumps(data, separators=(",", ":")).replace("<", r"\u003c")
    args.output.write_text(template.replace("/*DATA*/", payload), encoding="utf-8")
    print(f"{args.output} • {data['tileset']} • {len(data['rooms'])} rooms")


if __name__ == "__main__":
    main()
