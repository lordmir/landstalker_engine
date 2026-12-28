#ifndef _SPAWN_WORLD_H_
#define _SPAWN_WORLD_H_

#include "SpawnRecord.h"
#include "conditions/ConditionData.h"
#include "world/World.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct GameState;
struct EntitySpawnRules;

namespace RoomAct {

// world::World over a room as CheckFlags sees it (loadroomsprites.asm:655-663): the entities' spawn
// records as InitialiseSprites left them (SpawnRecord: no bodies yet), the player as they arrived
// (InitPlayerForRoom and SetPlayerArrivalZ run first: their fields are final), the story's flags
// and items, and the controller playback word. The room actions' evaluator (RoomActions.h) reads
// their tests through it and writes their actions with its spawn-time writes below; the Lua
// room_spawn hook and the lua: entries run over it too (RoomSession::RunRoomActions), whose writes
// of the records are World's spawn-time ones (Spawning, WriteSpawn, Retype: API 3).
//
// Reads of an entity give its record's bytes as the game has them at this point: X and Y $7F parked
// (both: HideSprite; X alone: the item rules and park), $FF at the end of the list, Action and
// PrevAction 0 (cleared at spawn), standing on nothing (SpriteUnderneath $FFFF). The fields
// InitSpritePositions and gravity work out later (floor, on_floor, ground_type, hitbox_z_end_low)
// aren't set yet: reading one throws std::invalid_argument (liblandstalker refuses them in a room
// action). Every record is an entity here, past the end of the list too (EntityCount), as the
// game's table still holds them.
//
// Every write is journaled before it is made (Mark, RollBack). The world's own generic writes
// (Write, Hide) are those the conditions' vocabulary makes; the spawn-time ones are its own.
//
// For Lua (Parts::story), what isn't the records', the player or the flags is another world's (the
// engine's EngineWorld over the session: its declared values, story writes, items given and taken,
// chests, rooms visited, sounds, random numbers and type names, journaled there): Mark and RollBack
// take both, so a failed Lua call is undone whole. Without one, those are refused as the stock
// chain never makes them (a sound, a random number) or aren't kept (MEMORY, LUA_STATE).
class SpawnWorld : public world::World
{
public:
    struct Parts
    {
        std::vector<SpawnRecord>& records;
        const SpriteBody& player;            // as they arrived
        GameState* state = nullptr;          // null: every flag clear, no flag written, no items
        uint16_t* playback = nullptr;        // g_ControllerPlayback's word; null: not kept (PLAYBACK)
        const EntitySpawnRules* rules = nullptr; // the ambush poses SetSpriteRotationAnimFlags reads
        uint16_t room = 0;                   // g_CurrentRoom (Story::ROOM)
        std::string room_name;               // for Describe
        world::World* story = nullptr;       // the rest of the story, for Lua (above); null: none
        uint16_t original_room = 0;          // g_OriginalRoom (Story::ORIGINAL_ROOM, with story)
        uint8_t music = 0;                   // g_BGM: the previous room's track (Story::MUSIC, with story)
    };
    explicit SpawnWorld(const Parts& parts);

    // world::World
    uint32_t Available() const override;
    int EntityCount() const override;
    // Every record, as EntityCount: before the entities are placed, entity_count counts them all
    // (docs/lua_api.md), the load-time end a record's X byte
    int ListLength() const override;
    int64_t Read(int body, world::Field field) const override;
    // gravity, not_solid, hidden (StateFlags bit 0 alone) and facing (SetFacing's) of an entity
    void Write(int body, world::Field field, int64_t value) override;
    // HideSprite (HideRecord)
    void Hide(int body) override;
    uint32_t FlagCount() const override;
    bool Flag(uint32_t id) const override;
    void SetFlag(uint32_t id, bool set) override;
    uint32_t ItemLimit() const override;
    int ItemCount(uint16_t item) const override;
    bool ItemCarried(uint16_t item) const override;
    int64_t Read(world::Story story) const override;
    std::optional<int64_t> Value(world::Lifetime lifetime, std::string_view key) const override;
    void SetValue(world::Lifetime lifetime, std::string_view key, int64_t value) override;
    void Sound(uint8_t id) override;
    int Random(int range) override;
    std::string Describe(int body) const override;
    std::size_t Mark() override;
    void RollBack(std::size_t mark) override;
    // The story's writes (with Parts::story): PLAYBACK here (SetPlayback), the others the story's
    void Write(world::Story story, int64_t value) override;
    uint32_t ChestCount() const override;
    bool Chest(uint32_t id) const override;
    void SetChest(uint32_t id, bool set) override;
    uint32_t RoomCount() const override;
    bool RoomVisited(uint32_t room) const override;
    void SetRoomVisited(uint32_t room, bool set) override;
    void GiveItem(uint16_t item) override;
    bool TakeItem(uint16_t item) override;
    std::optional<uint16_t> Equipped(int slot) const override;
    std::string TypeName(int type) const override;
    // API 4's playback: where it stands and the sequences, the session's (as the load found it:
    // the word is this world's, Read and Write(Story::PLAYBACK), and so is the owner once it is
    // written, PlaybackWrittenBy); its commands aren't run here (std::invalid_argument: in a frame,
    // room_load or later)
    PlaybackView ReadPlayback() const override;
    // API 6's Friday: the session's (GAME_STATE)
    FridayView ReadFriday() const override;
    std::vector<std::vector<PlaybackStep>> PlaybackSequences() const override;
    void PlayInput(uint32_t sequence) override;
    void LockPlayerInput() override;
    // API 3's spawn-time writes (World::Spawning), each one of the writes below: X and Y a cell
    // byte (MoveTo with the other byte as the record has it; an X of $7F ParkX, one with bit 7 the
    // end of the list with Y kept; a Y keeps the record parked by X or ending the list), Z SetZ,
    // HIDDEN SetHidden, PARKED_X ParkX, BEHAVIOUR_WORD SetBehaviourWord, END_LIST EndList
    bool Spawning() const override { return true; }
    void WriteSpawn(int body, world::SpawnField field, int64_t value) override;
    void Retype(int body, const world::SpawnRetype& retype) override;

    // The spawn-time writes (the room actions' vocabulary), on a slot below EntityCount (the
    // caller's check), each as the game's code writes the record:
    // - MoveTo: the X:Y word (MoveSprite): the cell, which brings a record parked or ending the list
    //   back; its sub-cell and Init* kept. x below $80 (a cell, not the end marker).
    void MoveTo(int slot, int x, int y);
    // - SetZ: the Z word (SetSpriteZ)
    void SetZ(int slot, uint16_t z);
    // - SetFacing: RotationAndSize's facing bits, 0-3 NE SE SW NW (its size kept), then
    //   SetSpriteRotationAnimFlags (SetSpriteFacing): posed for it (pose_refresh); an ambush sprite
    //   (the spawn rules' poses that don't flip with facing) its CombatFlags $40 (_initAmbush: none
    //   of the bits the record keeps)
    void SetFacing(int slot, int facing);
    // - SetHidden: StateFlags' SF_HIDDEN alone (bclr / bset #SF_HIDDEN)
    void SetHidden(int slot, bool hidden);
    // - ParkX: the X byte $7F (move.b #$7F,(a0)): Y as it was ($FF if the record ended the list,
    //   which it then doesn't)
    void ParkX(int slot);
    // - SetBehaviourWord: the BehavParam:BehavCmd word (clr.w BehavParam)
    void SetBehaviourWord(int slot, uint16_t word);
    // - EndList: the X:Y word $FFFF: every walk of the sprite table stops there
    void EndList(int slot);
    // - Retype: SpriteType (Dialogue's low byte), SpriteGraphic, Height and RotationAndSize written
    //   raw (no pose refresh), TileSource's palette select set (ori.b #TSBF_PALETTE: palette 3) and
    //   RF_LAYOUT_DIRTY; nothing worked out from the old type at spawn is redone
    void Retype(int slot, const Cond::Retype& retype);
    // - SetPlayback: g_ControllerPlayback's word (needs PLAYBACK), a room action's (Lua's is
    //   Write(Story::PLAYBACK))
    void SetPlayback(uint16_t word);
    uint16_t Playback() const;
    // Who wrote the word last as they spawned, the playback's owner from then (ReadPlayback's too)
    enum class PlaybackWriter : uint8_t { NONE, ROOM, LUA };
    PlaybackWriter PlaybackWrittenBy() const { return playback_writer; }

    const std::vector<SpawnRecord>& Records() const { return parts.records; }

private:
    SpawnRecord& Record(int slot);
    const SpawnRecord& Record(int slot) const;
    // Journals slot's record before a write
    SpawnRecord& Change(int slot);

    struct Undo
    {
        enum class Kind : uint8_t { RECORD, FLAG, PLAYBACK };
        Kind kind = Kind::RECORD;
        std::size_t slot = 0;
        SpawnRecord record;
        uint16_t flag = 0;
        bool was_set = false;
        uint16_t playback = 0;
        PlaybackWriter writer = PlaybackWriter::NONE;
    };

    // The story world's (Parts::story) rest, or "not here" for what it alone has
    world::World& Story() const;

    void WritePlayback(uint16_t word, PlaybackWriter by);

    Parts parts;
    PlaybackWriter playback_writer = PlaybackWriter::NONE;
    std::vector<Undo> journal;
    // Mark's: where the journal and the story world's stood
    struct Marked
    {
        std::size_t journal = 0;
        std::size_t story = 0;
    };
    std::vector<Marked> marks;
};

} // namespace RoomAct

#endif // _SPAWN_WORLD_H_
