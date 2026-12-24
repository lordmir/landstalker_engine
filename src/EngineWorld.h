#ifndef _ENGINE_WORLD_H_
#define _ENGINE_WORLD_H_

#include "BehaviourContext.h"
#include "world/World.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// What conditions and scripts read of a body, as the game's sprite struct holds it (entity.inc), each
// field one accessor (world::Field's meanings, liblandstalker's Conditions encodings): the Lua API
// reads them through EngineWorld, and the WaitForCondition evaluator is to read the same accessors.
namespace body_fields
{
    // X, Y: the cell bytes (CalcSpriteHitbox's, moved by a step's crossing)
    inline int64_t X(const SpriteBody& body) { return body.cell_x; }
    inline int64_t Y(const SpriteBody& body) { return body.cell_y; }
    // SubX, SubY: CentreX & $F (MoveSpriteForward keeps SubX so)
    inline int64_t SubX(const SpriteBody& body) { return body.centre_x & 0x0F; }
    inline int64_t SubY(const SpriteBody& body) { return body.centre_y & 0x0F; }
    // The cell and the sub-position as one number: X * 16 + SubX
    inline int64_t FineX(const SpriteBody& body) { return X(body) * 16 + SubX(body); }
    inline int64_t FineY(const SpriteBody& body) { return Y(body) * 16 + SubY(body); }
    // Z (word), and its low byte (the game compares a byte, $2F)
    inline int64_t Z(const SpriteBody& body) { return body.box.z; }
    inline int64_t ZLow(const SpriteBody& body) { return body.box.z & 0xFF; }
    // FloorHeight, and whether Z's low byte is it (a byte compare: $20, $22)
    inline int64_t Floor(const SpriteBody& body) { return body.floor_height; }
    inline int64_t OnFloor(const SpriteBody& body) { return ZLow(body) == body.floor_height ? 1 : 0; }
    // RotationAndSize >> 6: 0-3, NE SE SW NW
    inline int64_t Facing(const SpriteBody& body) { return body.facing >> 6; }
    // The QueuedAction:Action1 word (Player_Action for the player)
    inline int64_t Action(const SpriteBody& body) { return body.action; }
    // The FallRate:JumpRate word
    inline int64_t FallJumpRate(const SpriteBody& body) { return body.fall_rate << 8 | body.jump_rate; }
    // InteractFlags bit 7
    inline int64_t Hostile(const SpriteBody& body) { return (body.interact & SpriteBody::IF_HOSTILE) ? 1 : 0; }
    // world::PARKED_NO, _X (X byte $7F) or _XY (X/Y word $7F7F)
    inline int64_t Parked(const SpriteBody& body)
    {
        return body.parked == SpriteBody::Parked::XY ? world::PARKED_XY
               : body.parked == SpriteBody::Parked::X ? world::PARKED_X
                                                      : world::PARKED_NO;
    }
    // FallRate bit 7 clear
    inline int64_t Gravity(const SpriteBody& body) { return (body.fall_rate & SpriteBody::FALL_RATE_NO_GRAVITY) ? 0 : 1; }
    // GroundType & $3F (GroundHeight:GroundType's low byte)
    inline int64_t GroundType(const SpriteBody& body) { return body.ground & 0x3F; }
    // HitBoxZEnd's low byte ($2C)
    inline int64_t HitboxZEndLow(const SpriteBody& body) { return body.box.z_end & 0xFF; }
    // StateFlags bit 4 (spawn byte 6 bit 4: the archive's not_solid)
    constexpr uint8_t STATE_NOT_SOLID = 0x10;
    inline int64_t NotSolid(const SpriteBody& body) { return (body.state_flags & STATE_NOT_SOLID) ? 1 : 0; }
    // CombatFlags bit 1
    inline int64_t WalkBackwards(const SpriteBody& body)
    {
        return (body.combat_flags & SpriteBody::CF_WALK_BACKWARDS) ? 1 : 0;
    }
    // SpriteUnderneath as a body: world::NOBODY, world::PLAYER, or a slot (bodies' index less 1)
    inline int64_t StandingOn(const SpriteBody& body)
    {
        return body.underneath < 0 ? world::NOBODY : body.underneath == 0 ? world::PLAYER : body.underneath - 1;
    }
}

// world::World over a behaviour command's Context (EntityBehaviours), or over the room's parts
// outside a tick (the Lua hooks, RoomSession): what a Lua call reads and writes. Bodies are the
// room's (the player bodies[0], slot k bodies[k + 1], every room entity: no cap); the story (flags,
// items, gold, health, declared values) is the session's GameState (EntityBehaviours::SetSession),
// absent without one (GAME_STATE, MEMORY and LUA_STATE not Available); sounds go to the queue given
// after those before; random numbers are the frame's g_RNG. Every write is kept in the behaviours'
// journal (TickJournal) before it is made, so Mark and RollBack undo a call's writes, and a looping
// tick undoes them with the rest of its own.
class EngineWorld : public world::World
{
public:
    struct Parts
    {
        EntityBehaviours& owner;
        SpriteList& bodies;
        std::vector<uint8_t>& sounds;
        GameRandom& random;
        EntityBehaviours::Context* context = nullptr; // a tick's (for its messages), or none
    };
    explicit EngineWorld(EntityBehaviours::Context& context);
    explicit EngineWorld(const Parts& parts);

    uint32_t Available() const override;
    int EntityCount() const override;
    int64_t Read(int body, world::Field field) const override;
    void Write(int body, world::Field field, int64_t value) override;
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

    // A body's field as conditions and scripts read it (body_fields), type its entity type: throws
    // world::Unsupported for a field whose state the engine doesn't keep yet (FieldInfo::needs)
    static int64_t ReadBody(const SpriteBody& body, world::Field field, uint16_t type);

private:
    // The bodies' index of a body (world::PLAYER or a slot); throws std::out_of_range past the room's
    std::size_t Index(int body) const;
    // A read (a cleared slot's), write or hide (none) of a slot past the room's entities: logged
    // once for each script record and slot. (The Lua API never names one: entity(k) is nil there.)
    void PastTheRoom(int body, const char* what) const;
    GameState& State() const;
    TickJournal& Journal() const { return parts.owner.GetJournal(); }

    Parts parts;
    std::vector<TickJournal::Mark> marks;
};

#endif // _ENGINE_WORLD_H_
