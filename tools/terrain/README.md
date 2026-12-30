# Terrain inspector

Build an offline HTML file from a ZIP produced by the engine's `extract_assets` tool.
Run from the project root with Python 3, Pillow and PyYAML installed.

```sh
build/tools/extract_assets/extract_assets landstalker_us.bin build/rooms.zip
python3 tools/terrain/inspect_rooms.py build/rooms.zip --room 355 -o build/terrain.html
```

Open the generated file directly in a browser. It embeds room data and artwork
for the chosen tileset. Keep generated files local. Change the room number to
explore another tileset, for example 41 for the Mercator Castle cells.

## Reading a sample

Click the room or heightmap and use the arrow keys to move. When surfaces
overlap, clicking the room selects the highest one. The heightmap allows
individual selection. Coordinates are zero-based heightmap indices. The 3 × 3
table shows neighbour heights relative to the centre, with dots outside the map.

The two planes use the engine's block projection. Background blocks start 16
pixels right of foreground blocks at the same map index. A heightmap cell at
(x, y, z) projects to layer indices (x + 12 − left − z, y + 12 − top − z).
The sample covers the two neighbouring blocks at these indices, four tiles
wide and two high. This rectangle includes the corners outside the projected
diamond, so adjacent samples can share tiles. The view shows static artwork
before runtime changes, animations or sprites.

## Comparing terrain

The inspector excludes the selected map, counts each remaining map once,
skips clipped samples and matches the impassable bit. Select exact relative
heights, just the signs of those differences, or the signs for four cardinal
neighbours. Cell type optionally matches the low byte of the heightmap word.
This byte describes gameplay and may have little connection to the material.

Hide layers to regroup patterns using just the enabled tiles. Priority tint
only affects display. Frequencies weight each matching cell equally. The
example list ranks whole patterns by number of distinct maps, then by cell
count. The most frequent tiles in individual slots may never occur together.
Patterns compare tile IDs and flags, even when underlying pixels are obscured.
Use the same palette for comparisons by staying in the current room.

Export samples saves JSON with the selection, filters and all matching cells.
Each includes the raw heightmap word, relative heights in row-major order,
projected top-left tile coordinates (u, v) without room margins, and both
arrays of eight tile words. Empty strings represent absent blocks or clipping.
The inspector does not modify the archive.

## Exploring materials

Enable **Material colours** and choose a sampling mode. Click a family under
the room to cycle through its occurrences. Try room 41 in **Artwork · room
walls** to compare its two walls with the floor.

| Mode | Region used for classification |
| --- | --- |
| Floor | Projected 32 × 16 diamond on a cell without the impassable flag. Ignores priority foreground tiles that might hide the surface. |
| Artwork · room walls | Staggered 16 × 16 blocks across the whole composited room, independent of the heightmap. This includes scenery and floors. |
| Left or right cliff face | First 16 pixels below the corresponding diamond edge when the neighbour at +y or +x respectively is lower. Select the top cell. |

Each mask contains 256 pixels. The classifier accounts for transparency and
flips, then counts visible pixels by tile ID. Layer toggles affect the pattern
comparison and display only. The classifier ignores palette differences and
pixel arrangement within the mask. Decorations, shadows and occlusion can
split a material into several families or produce a misleading match.

The inspector learns from distinct maps in this tileset, including the current
map. It processes the most frequent exact tile histograms first. A histogram
can start a family if it occurs at least four times and has at least 128
painted pixels. Other samples join the closest existing reference if the sum
of the smaller counts for shared tile IDs reaches 128. Overlap is that sum
divided by 256. It measures shared tile coverage, not statistical confidence.
Numbers identify visual families within one mode and archive. They are not
original game material IDs.

**Same material family** restricts geometry comparisons for classified cells.
Artwork mode always matches by family alone. Other-map examples still exclude
the current map. Artwork coordinates index the staggered block grid. Its
exports contain four words per plane and no height data. Terrain exports
retain the original eight-word top rectangle even for cliff faces. The
`reference` field lists tile ID and pixel count pairs for the selected family.

Run the classifier tests with `node tools/terrain/materials.test.cjs`.

## Warps and wall patterns

Select an entry below the scene. For example, in the US Castle inspector
choose room 38, NW (10, 29). Click room 760 in the comparison strip to
inspect its copy of the arch. **Go back** restores the previous highlight.

Warp sources come from the room's warp table, including inherited warps for
variants. Each source cell appears once. Coordinates are zero-based heightmap
indices. A fixed door label indicates a matching entry in the separate door
table. The inspector compares 48 × 64 pixel windows using the source floor
type, warp type and span as grouping keys. Windows shift towards the wall
for NE and NW entrances. Each score counts positions with identical pairs
of background and foreground tile words, including priority and flips.
Clipped positions and positions empty in both samples are excluded. At least
12 comparable positions are required. The best result per other map is
retained and up to seven are shown, using the current palette. A match can
include ordinary wall artwork or omit parts of a large entrance.

Wall candidates are three nonzero background blocks stacked vertically,
starting within the first four block positions from the topmost nonzero
background block in each screen column. The detector follows either
isometric axis for at least three columns and two full cycles of a pattern
one to four columns wide. Colours show the phase within the cycle.
Runs can overlap and include floors. They use local block IDs within a map,
independent of heightmap data. Try the 11-column strip in room 355.

Run both test suites with `node --test tools/terrain/*.test.cjs`.

## Edges and corners

In room 356 choose **Convex · right high** and **Low FG**. Click an amber
marker or use Next to reach (22, 8). Look at the tile just above and right
of the vertex. Compare the opposite corner in **Convex · left high**.
The panel uses its own layer selector, independent of the room display.
Export JSON saves the selected patch, modes and samples from other maps.

Each vertex joins four heightmap cells. Coordinates identify the first cell
(x, y) of the 2 × 2 square. In screen order the cells lie above, right,
below and left of the vertex (bits 0–3 of the upper-level mask). One high
cell is convex, one low cell is concave, and two adjacent high cells give
a straight edge named for the downhill direction. The sample is 4 × 4
tiles centred on the vertex at the upper elevation. Flat terrain, diagonal
saddles, more than two elevations, fully blocked upper surfaces and clipped
samples are skipped. Same drop also requires equal vertical step size.

For each position, average each painted tile word's frequency across distinct
other maps containing that shape. Blanks and fully transparent tiles count
toward the denominator only. Low and high foreground are separate, and flips
are significant. The table reports the most frequent painted word even if it
is rare. Read the percentage before inferring a rule. Decorations and hidden
background tiles are included. The panel makes no material assumptions.

## Blue boundary alignment

Generate with `--room 356 --vertex 22 8` to start at the second convex
right-high corner. **Blocked boundary** projects each walkable cell side
adjacent to a cell with the 0x4000 flag, at the walkable cell's elevation.
This is a terrain boundary. A player's centre stops earlier because the
player has a hitbox. Ordinary falls, higher floors and map limits are
separate categories. Flat sides are counted once from each neighbour.

**Blue alignment** tests the visible static composite for palette colours
#4890D8 and #004890, including tile flips and transparency. Each side
crosses 16 pixel columns. Green indicates a blue pixel within one vertical
pixel of that column's projected edge, pink a miss. Off-screen columns
are excluded. The corner close-up splits these counts above and below the
vertex. Both views measure the original artwork regardless of display filters.
The colour test is disabled if the room palette lacks either colour.

**Fit by direction** shifts the whole-room overlay vertically towards the
source cell by the most blue-rich offset in each direction (−8 to +8).
Direction is the side of the walkable diamond on screen. The close-up and
table retain the geometric reference. Blue scenery can give false positives
and decorations can cover trim. The measured shift describes artwork only.

## Region overlay

Use `--room 356 --regions` or tick **Region overlay**. Toggle each group
independently. The colours follow the annotated example of room 356.

- Red traces sides against impassable cells. Higher floors, ordinary drops
  and the outside of the map are separate in the boundary analysis.
- Orange (+y) and blue (+x) show projected vertical faces down to a lower
  neighbour. Each level adds 16 pixels. Nearer terrain covers more distant
  faces. Disable **Clip faces to artwork** to see the full projection.
  An impassable neighbour's height can be a placeholder. Even a painted
  pixel within the projection can belong to unrelated artwork.
- Yellow outlines each warp source cell, including multi-cell entrances.
  Stairs use dashed lines. The warp table gives the threshold, not the
  extent of an arch or door graphic.
- Magenta marks painted pixels above the first projected surface per
  screen column (all painted pixels in columns without terrain). This
  estimates the backdrop and can include isolated scenery. It does not
  infer wall thickness, side or a shared template.

Artwork tests use the static composite of both layers regardless of
display filters. The unpainted percentage is based on in-frame face
pixels after terrain occlusion and before clipping to artwork.

## Labyrinth map designer

Build the separate offline page from the same ZIP, then open it in a browser.

```sh
python3 tools/terrain/design_map.py build/rooms.zip -o build/designer.html
```

The designer uses Tileset17 and room 356's palette. Start with the small
example, choose **New map** for an empty or filled grid up to 64 × 64,
or choose **Room 356** for the original heightmap with inferred artwork.
The plan at lower left selects hidden cells. The coordinates are zero-based
heightmap indices. Scroll to zoom, hold Space and drag to pan, or use Fit.

- **Select** edits one cell. Click a material to fill an empty cell. Each
  height level moves the floor up 16 pixels. Impassable toggles flag value
  4 in the four-bit field (word mask 0x4000). The type byte is
  independent of the material. Selecting ice artwork does not set ice physics.
- **Paint** takes the last selected surface's properties as the initial
  brush. Changes to the brush apply to future strokes. A stroke keeps the
  destination's existing block corrections and notes. Erase removes them.
  Raise and Lower act once per cell per stroke. Undo and Redo include
  whole strokes, map replacement and individual property edits.
- **Edges, faces and flags** controls the rim mask (NE, SE, SW, NW in
  bits 0–3) and face depths. Auto marks sides against blocked, empty or
  lower cells. Only Moss currently has inferred blue edge recipes.
  Left faces use +y and right faces +x. Empty cells represent 0x4000.
  Face depth defaults to the drop, with zero as the base of empty space.
- **16×16 blocks** shows the foreground and background placements touching
  the selected floor or wall band. Select a thumbnail to outline its entire
  block on the map. Choose a replacement from the palette or enter a hex
  ID from 0000 to 03FF. A shared placement changes for every cell touching
  it. **Blank** clears that placement. **Reset block** restores the fit.
  Room 356 can copy one original placement or all blocks touching a face.

**Export JSON** saves the editable cells, packed heightmap and review list.
Each entry in `blockEdits` records the cell, face, plane, slot, suggested
ID and replacement ID. It follows the face when raised or lowered and
becomes inactive while the face is hidden. Open JSON also accepts earlier
tile designs. Legacy tile corrections guide the fit and may look different
when no exact block exists. Export before switching files.

**Export CSV ZIP** creates an asset overlay for the prototype's startup
room (240). Combine it with an extracted archive in a new file.

```sh
python3 tools/terrain/apply_design.py build/rooms.zip ~/Downloads/The-crossing-csv.zip build/playtest.zip
build/tests/archive_check build/playtest.zip
```

The overlay contains the foreground, background and heightmap CSVs under
`rooms/maps/LabDesign/`, two blocksets, a private indexed PNG and its
metadata, and Room240.yaml. Keep these together. The plane entries index
the combined blocksets. The heightmap starts with the hex left,top offset.
Use JSON for further editing.

The designer uses the older tile recipes as a visual target to select
whole blocks from the two original blocksets. The preview and CSV use
the same block IDs and native flips and priority bits. Independent room
walls, warps and entities are outside this workflow.

New maps use revised Moss rims and distinct intermediate wall bands.
The right middle band is provisional. Older JSON retains its previous
suggestions, including in cells without overrides.

## Whole-tile study

Generate a standalone visual review with Python and Node.js.

```sh
python3 tools/terrain/study_tiles.py build/rooms.zip ~/Downloads/The-crossing.json -o build/tile-study.html
```

The study projects floor and face masks onto 8×8 screen positions in
designer draw order. Each signature lists the visible patch slots in
pixel scan order, distinguishing the first, middle and last wall bands.
Nearby edges use only directions near each slot. Full masks include all
four edge bits of every contributing cell. Original BG and FG words are
composited with priority and flips before matching indexed pixels to
Tileset17. Equivalent artwork uses a canonical tile ID.

Results are conditional on a Moss-heavy map, identified using the
original interior artwork. The material filter is a heuristic. Each test
excludes the entire target map from voting. Counts pool positions across
test maps, so large test rooms contribute more observations. Agreement
is a ranking aid. In particular, decorative floors vary across maps.
The review suggests changes only for fully covered composite positions
with at least three supporting maps. Votes include blanks and composites.
Use Save review JSON to share choices. It does not modify the designer or
any engine archive.

## Vertical face patterns

Generate an offline comparison of 16×16 motifs with Python and Node.js.

```sh
python3 tools/terrain/wall_study.py build/rooms.zip -o build/walls.html
```

Choose a face and band to see its common tile quartets and examples.
Compare the original foreground and background blocks, the visible
upper and lower 2×2 windows, or just the pixels inside the sloped band.
Each side spans three tile rows. Its middle row determines which native
block is sampled. On the left that row starts a foreground block and on
the right it finishes one. Single-level faces have a separate category.

The report uses the Moss map selection from the whole-tile study.
It filters occluded and mostly transparent bands, then omits empty
blocks in each native layer view. Priority is ignored for native tile
identity but respected when composing the visible views. Screens use
room 356's palette. The prediction table holds out one whole map at a
time. The spacing table compares repetitions with a within-run shuffle
expectation. Neither identifies a random number generator.

## Corners, reference blocks and wall joins

New maps use recipe 3. With automatic rims, a missing or blocked diagonal
beside two level walkable neighbours adds an interior corner. A walkable
lower diagonal leaves the corner open. The per-side controls in **Edges,
faces and flags** affect active Moss rims. Automatic styles use blue for
void or blocked neighbours, plain for lower walkable cells and dark at
the grid perimeter. These are visual hypotheses. They do not set movement
flags. Manual masks default to blue. Old designs retain their saved recipe
unless upgraded. Existing slot overrides always win.

Room 356 exposes both original 2×2 blocks for the selected slot. The row
order is top then bottom. The reference always uses the original geometry.
**Original FG priority** marks nonzero foreground tile IDs with the P bit
in pink. It shows possible occlusion, independent of player position.
**Restore edited floor slots** updates existing top overrides on unchanged
heightmap cells using their original FG word (BG when FG is empty). A
high-priority BG over a low-priority nonempty FG is skipped. This operation
is undoable. It does not reconstruct the entire original plane composition.

**Moss wall patterns** is optional. Generate after shaping the wall. The
seed chooses among observed neighbours on straight blue-rim runs of equal
height and depth. Changing the seed regenerates the map when you click
Generate or Next seed. Clear generated tiles removes only overrides tagged
as generated. Manual face edits exclude that side's run. Generated choices
are stored as overrides in JSON. Regenerate after changing the terrain.

Inspect original joins lists complete six-word face bands, including the
sloped ends. Hover over a thumbnail for the tile words and sample count.
A horizontal pair must have occurred at least twice in matching roles, and
a vertical pair must agree on its shared two words. Vertical combinations
can be new. Runs are solved independently, so unusual junctions and steps
may still need manual edits. To reproduce the curated table, run

```sh
python3 tools/terrain/wall_rules.py build/rooms.zip > build/wall_rules.json
diff tools/terrain/wall_rules.json build/wall_rules.json
```

## Black boundary masks

In **Edges, faces and flags**, choose **black mask** on a Moss SW or SE
rim to use a floor tile in the background and a black triangle in the
foreground. The floor slots marked BG edit the base. The corresponding
FG mask patch edits the overlay. Its last four slots normally stay empty.
This style cuts off earlier artwork within the vertical drop below the
edge. Use it at silhouettes. Dark remains a separate single-layer style.

Room 356 detects the original pair when opened from the example button.
For saved Room 356 designs, **Apply original black masks** converts only
automatic sides with matching original heightmap cells and tile pairs.
The SW run at (16–22, 13) has BG 007F/0080 and low FG 00B7H/00B6H.
At (16, 13) the first foreground word is 00AE and a 0077/0087,
0087/0097 block continues below. Treating a meeting with a blue NW
edge as the trigger for this short wall is an inference from this example.
The SE mask uses 00B6/00B7. Other junctions may need manual artwork.
Native layer pairs survive CSV export when their background is opaque,
low priority and no later artwork overlaps them.

## Shared floor corners

Recipe 4 (new maps) resolves shared floor slots between level Moss cells
using the edge styles on both sides. This covers plain drops, dark exits
and blue-to-plain junctions. It includes the priority words observed on
the upper side of plain NE and NW drops in room 356. These are suggested
tile choices, not a general solution for sprite occlusion. Local edits
still win. Older designs keep their original recipe until you choose
**Enable shared corner tiles and edge inference** in the edge controls.

## Southern doorway artwork

Recipe 5 recognises three consecutive walkable Moss cells at equal height.
Place floor types 02, 00, 06 along +x for southeast or 03, 00, 06 along
+y for southwest. The marker keeps its ledge. The next two cells use plain
edges and zero automatic face depth. Explicit depth settings take precedence.
Two parallel lanes use room 356's threshold patterns. Other rooms can have
different artwork and priority, so tile overrides still take precedence.
These settings affect drawing only and do not create a warp.
Earlier designs can opt in under Edges, faces and flags.

## Overlapping terrain

Enable **Overlaps** in the toolbar. The gold paths show where Nigel can
drop to low sprite priority while standing on the floor. Use the arrows
or cell list to focus a path, including one hidden by scenery. The
16×16 inset shows all subcell positions, with x increasing right and y
down. The check follows IsSpriteHighPriority for the original player
size 8, including its two special near-centre cases and twelve diagonal
steps. It does not model reachability, moving platforms or jumping.

Cyan squares predict foreground priority from the three centre sight
lines. Each rise projects two tile rows per level, across half a cell
for side rays and a full cell for the diagonal. White outlines indicate
predictions linked to the selected path. A partial path can have no
centre hit. In room 356, enable **Original FG priority** too to compare
with nonzero P words in the original foreground. Shared positions are
green, predictions alone cyan and original positions alone pink. These
overlays do not change tile assignments or exported data.

## Automatic foreground priority

Enable **Auto foreground priority** in the sidebar to apply the overlap
predictions to the design. The switch is saved as `autoPriority` in JSON.
The fitter uses predicted priority when choosing blocks. A manual
replacement retains the priority bits in its definition. Use Reset block
to return to automatic selection.

With the switch on, Assigned FG shows the visible high-priority positions
going into the CSV export, including manual edits. Turning off Overlaps
only hides the visualisation. Disabling Auto foreground priority restores
normal recipe behaviour, including any priority bits in the recipes.

## Separate plane editor

Build the separate offline editor using the same extracted archive.

```sh
python3 tools/terrain/design_blocks.py build/rooms.zip -o build/blocks.html
```

It uses room 356's palette and the combined BT17_00 and BT17_02 dictionary.
Block IDs in the palette are hexadecimal. The first 781 entries are
primary and the remaining 243 secondary. A block carries four 8×8 words
including their H, V and P flags. The editor keeps them together.

- **Original room 356** starts with the extracted block planes, including
  scenery outside the heightmap. This source stays fixed while editing the
  heightmap. With no edits its map CSV values round trip exactly.
- **From heightmap** uses the tile designer's rendered terrain as a visual
  target. For each plane it scores complete native blocks against the
  composite visible with the opposite plane held fixed. Two passes in
  each starting order let it compare alternatives in each vertical strip.
  Results approximate the target. The solver cannot infer decorative
  scenery absent from it. Priority affects the score, but the P bits of an
  existing block cannot be changed independently.
- **Terrain** edits material, elevation, flags and type. Open JSON accepts
  existing tile designs and imports their slot overrides as part of the
  target. Loading a block project restores its source and manual edits.
  The two editors use separate browser drafts.
- **Foreground** and **Background** select staggered block grids. Use Grid
  to inspect alignment. Select a position to inspect its native words and
  usage. Similar to current ranks 36 visually related blocks. Choosing a
  brush enters Paint. Shift-click samples a block. Place here stamps the
  selected position. Erase pins block zero. Reset removes the edit. Clear
  edits affects only the active layer and supports Undo.
- **Save JSON** stores terrain, source and sparse absolute block edits in a
  labyrinth-blocks-v1 project. Source blocks are recomputed when opened.
  **CSV ZIP** freezes the resolved grids and full native dictionary for
  apply_design.py. The overlay uses room 240 with static graphics, empty
  entities and no warps. It does not export the original room's gameplay.
