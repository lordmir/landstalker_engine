"""Measure whole-tile predictions on unseen Labyrinth maps."""
import argparse
import json
import subprocess
from pathlib import Path
from zipfile import ZipFile

from design_map import reference_planes, load


def study(archive, design=None):
    with ZipFile(archive) as z:
        data = load(z, 356)
    unique = {}
    for room in data["rooms"]:
        if room["map"] not in unique or room["id"] == 356:
            unique[room["map"]] = room
    rooms = [dict(id=r["id"], style=r["sets"][1], height=r["height"], **reference_planes(data, r))
             for r in unique.values()]
    inputs = dict(rooms=rooms, pixels=data["pixels"], design=json.loads(design.read_text()) if design else None)
    result = subprocess.run(["node", Path(__file__).with_name("study.cjs")],
                            input=json.dumps(inputs), text=True, capture_output=True)
    if result.returncode:
        raise SystemExit(result.stderr)
    report = json.loads(result.stdout)
    report["palette"] = next(r["palette"] for r in unique.values() if r["id"] == 356)
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("design", type=Path)
    parser.add_argument("-o", "--output", type=Path, required=True)
    args = parser.parse_args()
    template = Path(__file__).with_name("study.html")
    if args.output.resolve() in (args.archive.resolve(), args.design.resolve(), template.resolve()):
        parser.error("Choose a separate output file")
    report = study(args.archive, args.design)
    args.output.write_text(template.read_text().replace("/*REPORT*/", json.dumps(report)), encoding="utf-8")
    print(args.output)


if __name__ == "__main__":
    main()
