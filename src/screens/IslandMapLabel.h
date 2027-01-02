#ifndef _SCREENS_ISLAND_MAP_LABEL_H_
#define _SCREENS_ISLAND_MAP_LABEL_H_

// The place name beside Friday on the island map (_drawLocationName, _outlineName:
// islandmaproutines.asm), as a picture made when the map is shown: the name in the dialogue's font,
// placed as the dialogue places it, with an outline of a pixel on every side. It is as wide as the name
// is (the game's sprites and buffers, and what they cut off or bend of the outline, aren't modelled).

#include "GameText.h"
#include "screens/Screen.h"
#include "screens/ScreenRules.h"

#include <functional>
#include <optional>

class TextFont;

namespace screens
{
    // The text in the rules' two slots. Its origin is where the game's text cursor starts from (the
    // label's column 0, row 0), so it is placed at label_coords. nullopt if nothing of it is drawn.
    std::optional<Picture> DrawLabel(const IslandMapRules::Label& rules, const TextFont& font, const GameText& text);

    // The label of the room the map is opened in (RmNum2), name giving a place's text
    // (AssetSource::GetItemOrMenuString); nullopt where the map has no place for the room
    std::optional<Picture> MakeIslandMapLabel(const IslandMapRules& rules, int original_room, const TextFont& font,
                                              const std::function<GameText(int name)>& name);
}

#endif // _SCREENS_ISLAND_MAP_LABEL_H_
