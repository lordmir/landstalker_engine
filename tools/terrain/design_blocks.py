"""Build the offline native 16x16 Labyrinth block editor."""
import argparse
import base64
import json
from pathlib import Path
from zipfile import ZipFile

from inspect_rooms import load


def block_assets(archive, data):
    room = next(r for r in data['rooms'] if r['id']==356)
    if data['tileset']!='Tileset17' or room['sets']!=['BT17_00','BT17_02']:
        raise ValueError('Expected room 356 with the Labyrinth blocksets')
    png = archive.read('graphics/tilesets/Tileset17.png')
    blocks = [row for name in room['sets'] for row in data['sets'][name]]
    if len(blocks)!=1024 or any(len(b)!=4 for b in blocks):
        raise ValueError('Expected 1024 blocks of four words each')
    return dict(pixels=data['pixels'],palette=room['palette'],blocks=blocks,
                  png=base64.b64encode(png).decode(),split=len(data['sets'][room['sets'][0]]),
                  **{key:room[key] for key in ('fg','bg','offset','height')})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('archive', type=Path)
    parser.add_argument('-o', '--output', type=Path, default=Path('blocks.html'))
    args = parser.parse_args()
    root = Path(__file__).parent
    template = root / 'block_editor.html'
    scripts = [root / (n+'.js') for n in ('design','overlap','engine_export','blocks','block_editor')]
    if args.output.resolve() in [p.resolve() for p in [args.archive, template, *scripts]]:
        parser.error('Choose a separate output file')
    with ZipFile(args.archive) as archive:
        data = load(archive, 356)
        assets = block_assets(archive, data)
    html = template.read_text().replace('/*SCRIPTS*/','\n'.join(p.read_text() for p in scripts))
    args.output.write_text(html.replace('/*ASSETS*/',json.dumps(assets)),encoding='utf-8')
    print(args.output)


if __name__ == '__main__':
    main()
