#include "screens/IslandMapLabel.h"

#include "dialogue/GlyphPlotter.h"

#include <algorithm>
#include <cstddef>
#include <vector>

namespace screens
{

std::optional<Picture> DrawLabel(const IslandMapRules::Label& rules, const TextFont& font, const GameText& text)
{
    dialogue::CheckGlyphSize(font);
    std::vector<Point> set; // From the cursor's first column and row
    int cursor = rules.x;
    for (const TextChar& c : text)
    {
        // As a name inserted in a text prints: a breaking space is a space, other codes are nothing
        if (c.control && !c.Is(TextChar::Control::BREAKING_SPACE))
        {
            continue;
        }
        dialogue::ForEachGlyph(font, c.control ? U' ' : c.value, [&](const TextFont::Glyph& glyph) {
            dialogue::PlotGlyph(glyph, cursor, 0, [&](int x, int y) { set.push_back({x, y}); });
            cursor += dialogue::GetGlyphAdvance(glyph);
        });
    }
    if (set.empty())
    {
        return std::nullopt;
    }

    const auto [left, right] = std::minmax_element(set.begin(), set.end(), [](const Point& a, const Point& b) { return a.x < b.x; });
    const auto [top, bottom] = std::minmax_element(set.begin(), set.end(), [](const Point& a, const Point& b) { return a.y < b.y; });
    constexpr int OUTLINE = 1;
    Picture picture;
    picture.width = right->x - left->x + 1 + 2 * OUTLINE;
    picture.height = bottom->y - top->y + 1 + 2 * OUTLINE;
    picture.origin_x = OUTLINE - left->x;
    picture.origin_y = OUTLINE - top->y;
    picture.slots.assign(static_cast<std::size_t>(picture.width) * static_cast<std::size_t>(picture.height), TRANSPARENT);
    const auto put = [&picture](int x, int y, int slot) {
        picture.slots[static_cast<std::size_t>(y + picture.origin_y) * static_cast<std::size_t>(picture.width) +
                      static_cast<std::size_t>(x + picture.origin_x)] = static_cast<uint8_t>(slot);
    };
    for (const Point& p : set)
    {
        put(p.x - OUTLINE, p.y, rules.outline);
        put(p.x + OUTLINE, p.y, rules.outline);
        put(p.x, p.y - OUTLINE, rules.outline);
        put(p.x, p.y + OUTLINE, rules.outline);
    }
    // The glyphs over the outline
    for (const Point& p : set)
    {
        put(p.x, p.y, rules.colour);
    }
    return picture;
}

std::optional<Picture> MakeIslandMapLabel(const IslandMapRules& rules, int original_room, const TextFont& font,
                                          const std::function<GameText(int name)>& name)
{
    const IslandMapRules::Location& place = rules.Find(original_room);
    return place.location < 0 ? std::nullopt : DrawLabel(rules.label, font, name(place.name));
}

} // namespace screens
