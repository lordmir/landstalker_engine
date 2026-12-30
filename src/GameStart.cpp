#include "GameStart.h"

#include "Player.h"
#include "RoomExits.h"
#include "RoomTransitions.h"
#include "SpriteCollision.h"
#include "TileSwaps.h"

#include <stdexcept>
#include <string>

RoomSession::GameStart MakeGameStart(const AssetSource& assets, GameState& state)
{
    const NewGameRules::IntroEnd& end = assets.GetNewGameRules().intro_end;
    RoomSession::GameStart start;
    start.room = state.location.room;
    start.position = state.location.position;
    start.playback_word = end.playback_word;
    // With no room left, as high above the floor as the Z the intro's end set (none)
    start.left_floor = start.position.z;
    if (!end.left)
    {
        return start;
    }
    const auto is_set = [&state](uint16_t flag) { return state.flags.IsSet(flag); };
    RoomGraphics left;
    try
    {
        left = assets.GetRoom(end.left->room);
    }
    catch (const std::exception& e)
    {
        throw std::runtime_error("the room the intro's end leaves (" + std::to_string(end.left->room) + ") can't be read: " + e.what());
    }
    ApplyRoomLoadTileSwaps(left, is_set);
    // LookupWarpDestination on the room left's table (WarpTbl: LoadAllWarps of its load), at the
    // cell CSA_0113 set: g_OriginalRoom, g_CurrentRoom (CheckForRoomTransition), the cell, $0808
    const std::vector<WarpEntry> warps = BuildWarpTable(left.warps);
    if (const WarpEntry* entry = FindWarp(warps, start.position.x, start.position.y))
    {
        state.original_room = entry->room;
        start.room = StoryRoom(assets.GetRoomTransitions(), entry->room, is_set);
        start.position.x = entry->target_x;
        start.position.y = entry->target_y;
        start.position.sub_x = 8;
        start.position.sub_y = 8;
    }
    // Player_FloorHeight there: the highest floor under them at the intro's place in it, as its
    // load's SetPlayerArrivalZ found it (GetHighestFloorUnder with d7 $FFFF), their box the
    // physics' (CalcSpriteHitbox)
    Player probe(assets.GetPhysicsRules(), assets.GetInputPlaybackRules());
    probe.Enter(left, end.left->position);
    const HeightmapCells cells = [&map = left.map](int x, int y) { return map.GetHeightmapCell(x, y); };
    start.left_floor = GetHighestFloorUnder(probe.GetSprites(), 0, cells, 0xFFFF).floor;
    return start;
}
