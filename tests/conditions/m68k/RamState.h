// tests/conditions/m68k/RamState.h: the game's work RAM ($FF0000-$FFFFFF) as the trigger handlers
// see it, and the engine-facing state mapped onto it: the player and the room's entities (the
// sprite table from Player_X, $80 bytes per slot), the flags, the inventory, the opened chests,
// the controller playback, g_TriggerSprite2LastPos, the player's hurt timer and special animation,
// and the sound queue. A test builds a RamState, runs a handler on it (ConditionOracle.h) and reads
// the result back through the same names (Symbol, FlagChanges, ...).
//
// Every address is the disassembly's (/home/hase/landstalker_disasm/code/include/ram.inc and
// include/structs/entity.inc; ram.inc is shared by all six releases, and the handlers use the same
// absolute addresses in all of them: ConditionOracle.h's Analyse checks the bytes).
//
// Numbering: Sprite(n) is the game's sprite n (0 = the player, at Player_X; n at Player_X + n*$80).
// Entity(k) is the room entity k counted from 0, as behaviour scripts' Slot and condition files
// count: Entity(k) == Sprite(k + 1).
//
// Header-only, C++20, standard library only.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace cond_oracle
{
    namespace ram
    {
        constexpr uint32_t BASE = 0xFF0000;
        constexpr uint32_t SIZE = 0x10000;

        constexpr uint32_t SOUND_QUEUE = 0xFF0FA0;               // ram.inc:451, 4 words (trap #0, startup.asm:276-294)
        constexpr int SOUND_QUEUE_WORDS = 4;
        constexpr uint32_t FLAGS = 0xFF1000;                     // ram.inc:482 (g_AdditionalFlags is FLAGS+$20)
        constexpr int FLAG_BYTES = 0x40;                         // to g_Inventory: ids $000-$1FF
        constexpr uint32_t INVENTORY = 0xFF1040;                 // ram.inc:484, a nibble per item (id & $3F)
        constexpr int INVENTORY_BYTES = 0x20;                    // GetItemInventoryQty: (id & $3F) >> 1
        constexpr uint32_t CHEST_OPEN_FLAGS = 0xFF1080;          // ram.inc:485, a bit per chest index
        constexpr int CHEST_BYTES = 0x20;                        // CheckIfChestOpened: a byte index >> 3
        constexpr uint32_t PLAYER_HURT_TIMER = 0xFF1142;         // ram.inc:529
        constexpr uint32_t PLAYER_ANIMATION = 0xFF1145;          // ram.inc:534
        constexpr uint32_t CONTROLLER_PLAYBACK = 0xFF12DE;       // ram.inc:613 (word: input byte, then timer)
        constexpr uint32_t CONTROLLER_PLAYBACK_TIMER = 0xFF12DF; // ram.inc:614
        constexpr uint32_t TRIGGER_SPRITE2_LAST_POS = 0xFF12F0;  // ram.inc:631
        constexpr uint32_t PLAYER_X = 0xFF5400;                  // ram.inc:760
        constexpr uint32_t SPRITE1_X = 0xFF5480;                 // ram.inc:844
        constexpr uint32_t END_OF_SPRITE_TABLE = 0xFF5C00;       // ram.inc:2104, after Sprite15
        constexpr int SPRITE_SLOTS = 16;                         // the player and sprites 1-15
        constexpr uint32_t SPRITE_SIZE = 0x80;                   // entity.inc:302
        // The interpreter's stack, out of the game state's way (the game's own is around Stack,
        // $FFFC5A): writes there are the run's, not the game state's, and are not reported
        constexpr uint32_t STACK_TOP = 0xFFFF00;
        constexpr uint32_t STACK_BOTTOM = 0xFFFD00;
    } // namespace ram

    // Sprite struct offsets (include/structs/entity.inc; the same offsets as ram.inc's Player_*)
    namespace field
    {
        constexpr uint32_t X = 0x00, Y = 0x01, SUB_X = 0x02, SUB_Y = 0x03, ROTATION_AND_SIZE = 0x04, HEIGHT = 0x05,
                           STATE_FLAGS = 0x08, INTERACT_FLAGS = 0x0C, Z = 0x12, CENTRE_X = 0x14, CENTRE_Y = 0x16,
                           HITBOX_X_START = 0x18, HITBOX_X_END = 0x1A, HITBOX_Y_START = 0x1C, HITBOX_Y_END = 0x1E,
                           FALL_RATE = 0x20, JUMP_RATE = 0x21, GROUND_HEIGHT = 0x22, GROUND_TYPE = 0x23,
                           QUEUED_ACTION = 0x2C, ACTION1 = 0x2D, PREV_ACTION = 0x2E, ANIM_ACTION1 = 0x2F,
                           SPRITE_UNDERNEATH = 0x30, CHEST_INDEX = 0x37, AI_STATE = 0x37, COMBAT_FLAGS = 0x38,
                           FLOOR_HEIGHT = 0x39, CURRENT_HEALTH = 0x3E, HITBOX_Z_END = 0x54;

        // Every named byte of a slot, for Symbol (ram.inc:760-843)
        inline const char* NameAt(uint32_t offset)
        {
            struct Named
            {
                uint8_t offset;
                const char* name;
            };
            static const Named names[] = {
                {0x00, "X"}, {0x01, "Y"}, {0x02, "SubX"}, {0x03, "SubY"}, {0x04, "RotationAndSize"}, {0x05, "Height"},
                {0x06, "TileSource"}, {0x08, "StateFlags"}, {0x09, "Speed"}, {0x0A, "AnimCtrl"}, {0x0B, "SpriteGraphic"},
                {0x0C, "InteractFlags"}, {0x0D, "AnimPhase"}, {0x0E, "ScreenX"}, {0x10, "ScreenY"}, {0x12, "Z"},
                {0x14, "CentreX"}, {0x16, "CentreY"}, {0x18, "HitBoxXStart"}, {0x1A, "HitBoxXEnd"}, {0x1C, "HitBoxYStart"},
                {0x1E, "HitBoxYEnd"}, {0x20, "FallRate"}, {0x21, "JumpRate"}, {0x22, "GroundHeight"}, {0x23, "GroundType"},
                {0x24, "AnimationIndex"}, {0x26, "AnimationFrame"}, {0x28, "HeightmapOffset"}, {0x2A, "BehavParam"},
                {0x2B, "BehavCmd"}, {0x2C, "QueuedAction"}, {0x2D, "Action1"}, {0x2E, "PrevAction"}, {0x2F, "AnimAction1"},
                {0x30, "SpriteUnderneath"}, {0x32, "BehaviourLUTPtr"}, {0x36, "GoldOrChestContents"},
                {0x37, "AIState/ChestIndex"}, {0x38, "CombatFlags"}, {0x39, "FloorHeight"}, {0x3A, "Dialogue"},
                {0x3B, "SpriteType"}, {0x3C, "AttackStrength"}, {0x3E, "CurrentHealth"}, {0x40, "InitX"}, {0x41, "InitY"},
                {0x42, "InitSubX"}, {0x43, "InitSubY"}, {0x44, "InitRotAndSize"}, {0x45, "InitHeight"},
                {0x46, "InitTileSource"}, {0x48, "RenderFlags"}, {0x49, "SavedSpeed"}, {0x4A, "InitAnimCtrl"},
                {0x4B, "InitSpriteGraphic"}, {0x4C, "InitInteractFlags"}, {0x4D, "AICounter"}, {0x4E, "PrevScreenX"},
                {0x50, "PrevScreenY"}, {0x52, "InitZ"}, {0x54, "HitBoxZEnd"}, {0x56, "DrawOrder"}, {0x58, "TempHealth"},
                {0x5A, "TargetX"}, {0x5C, "TargetY"}, {0x5E, "SavedBehaviourLUTPtr"}, {0x62, "RepeatPtr"},
                {0x66, "RepeatCount"}, {0x67, "SavedBehavParam"}, {0x68, "InitCombatFlags"}, {0x69, "SavedBehavCmd"},
                {0x6A, "InitBehavParam"}, {0x6B, "InitBehavCmd"}, {0x6D, "MovedDirFlags"}, {0x6F, "AnimFlags"},
                {0x71, "TileCopySource"}, {0x72, "InitBehaviourLUTPtr"}, {0x76, "InitGoldOrChestCont"},
                {0x77, "ItemDrop"}, {0x78, "ItemDropProbability"}, {0x7A, "InitDialogue"}, {0x7B, "InitSpriteType"},
                {0x7C, "Defence"}, {0x7E, "MaxHealth"}};
            const char* best = "?";
            for (const Named& n : names)
            {
                if (n.offset <= offset)
                {
                    best = n.name;
                }
            }
            return best;
        }
    } // namespace field

    // The byte-addressed RAM image, big-endian like the 68000
    class Ram
    {
    public:
        Ram() : bytes(std::make_unique<std::array<uint8_t, ram::SIZE>>()) { bytes->fill(0); }
        Ram(const Ram& other) : bytes(std::make_unique<std::array<uint8_t, ram::SIZE>>(*other.bytes)) {}
        Ram& operator=(const Ram& other)
        {
            *bytes = *other.bytes;
            return *this;
        }
        Ram(Ram&&) noexcept = default;
        Ram& operator=(Ram&&) noexcept = default;

        static bool Contains(uint32_t address)
        {
            return (address & 0xFFFFFF) >= ram::BASE;
        }
        uint8_t U8(uint32_t address) const
        {
            return (*bytes)[Offset(address)];
        }
        void SetU8(uint32_t address, uint8_t value)
        {
            (*bytes)[Offset(address)] = value;
        }
        uint16_t U16(uint32_t address) const
        {
            return static_cast<uint16_t>((U8(address) << 8) | U8(address + 1));
        }
        void SetU16(uint32_t address, uint16_t value)
        {
            SetU8(address, static_cast<uint8_t>(value >> 8));
            SetU8(address + 1, static_cast<uint8_t>(value));
        }
        uint32_t U32(uint32_t address) const
        {
            return (static_cast<uint32_t>(U16(address)) << 16) | U16(address + 2);
        }
        void SetU32(uint32_t address, uint32_t value)
        {
            SetU16(address, static_cast<uint16_t>(value >> 16));
            SetU16(address + 2, static_cast<uint16_t>(value));
        }
        bool operator==(const Ram& other) const
        {
            return *bytes == *other.bytes;
        }
        // The first address from `address` on where the two images differ, or BASE + SIZE
        uint32_t NextDifference(const Ram& other, uint32_t address) const
        {
            std::size_t i = address - ram::BASE;
            while (i < ram::SIZE)
            {
                const std::size_t n = std::min<std::size_t>(64 - i % 64, ram::SIZE - i);
                if (std::memcmp(bytes->data() + i, other.bytes->data() + i, n) != 0)
                {
                    while ((*bytes)[i] == (*other.bytes)[i])
                    {
                        ++i;
                    }
                    break;
                }
                i += n;
            }
            return ram::BASE + static_cast<uint32_t>(i);
        }

    private:
        std::unique_ptr<std::array<uint8_t, ram::SIZE>> bytes;

        static uint32_t Offset(uint32_t address)
        {
            address &= 0xFFFFFF;
            if (address < ram::BASE)
            {
                char buffer[64];
                std::snprintf(buffer, sizeof(buffer), "$%06X is not work RAM", address);
                throw std::out_of_range(buffer);
            }
            return address - ram::BASE;
        }
    };

    // One sprite slot's fields
    class Body
    {
    public:
        Body(Ram& ram_, uint32_t base_) : ram(&ram_), base(base_) {}

        uint32_t Base() const
        {
            return base;
        }
        // The value SpriteUnderneath holds for something standing on this body: its offset
        // from Player_X (loadroomsprites.asm:430 resets it to $FFFF, none)
        uint16_t UnderneathValue() const
        {
            return static_cast<uint16_t>(base - ram::PLAYER_X);
        }

        uint8_t U8(uint32_t offset) const
        {
            return ram->U8(base + offset);
        }
        Body& SetU8(uint32_t offset, uint8_t value)
        {
            ram->SetU8(base + offset, value);
            return *this;
        }
        uint16_t U16(uint32_t offset) const
        {
            return ram->U16(base + offset);
        }
        Body& SetU16(uint32_t offset, uint16_t value)
        {
            ram->SetU16(base + offset, value);
            return *this;
        }

        uint8_t X() const { return U8(field::X); }
        uint8_t Y() const { return U8(field::Y); }
        Body& SetCell(uint8_t x, uint8_t y) { return SetU8(field::X, x).SetU8(field::Y, y); }
        uint8_t SubX() const { return U8(field::SUB_X); }
        uint8_t SubY() const { return U8(field::SUB_Y); }
        Body& SetSub(uint8_t sub_x, uint8_t sub_y) { return SetU8(field::SUB_X, sub_x).SetU8(field::SUB_Y, sub_y); }
        // RotationAndSize & $C0: NE $00, SE $40, SW $80, NW $C0
        uint8_t Facing() const { return U8(field::ROTATION_AND_SIZE) & 0xC0; }
        Body& SetFacing(uint8_t facing) { return SetU8(field::ROTATION_AND_SIZE, static_cast<uint8_t>((U8(field::ROTATION_AND_SIZE) & 0x3F) | (facing & 0xC0))); }
        uint8_t StateFlags() const { return U8(field::STATE_FLAGS); }
        Body& SetStateFlags(uint8_t value) { return SetU8(field::STATE_FLAGS, value); }
        uint8_t InteractFlags() const { return U8(field::INTERACT_FLAGS); }
        Body& SetInteractFlags(uint8_t value) { return SetU8(field::INTERACT_FLAGS, value); }
        bool Hostile() const { return (InteractFlags() & 0x80) != 0; } // IF_HOSTILE, entity.inc:74
        Body& SetHostile(bool hostile) { return SetInteractFlags(static_cast<uint8_t>((InteractFlags() & 0x7F) | (hostile ? 0x80 : 0))); }
        uint16_t Z() const { return U16(field::Z); }
        Body& SetZ(uint16_t z) { return SetU16(field::Z, z); }
        uint8_t FallRate() const { return U8(field::FALL_RATE); }
        Body& SetFallRate(uint8_t value) { return SetU8(field::FALL_RATE, value); }
        bool Gravity() const { return (FallRate() & 0x80) == 0; } // FALLR_NO_GRAVITY, entity.inc:104
        Body& SetGravity(bool on) { return SetFallRate(static_cast<uint8_t>((FallRate() & 0x7F) | (on ? 0 : 0x80))); }
        uint8_t JumpRate() const { return U8(field::JUMP_RATE); }
        Body& SetJumpRate(uint8_t value) { return SetU8(field::JUMP_RATE, value); }
        uint8_t GroundType() const { return U8(field::GROUND_TYPE); }
        Body& SetGroundType(uint8_t value) { return SetU8(field::GROUND_TYPE, value); }
        // QueuedAction:Action1, the word Player_Action names
        uint16_t Action() const { return U16(field::QUEUED_ACTION); }
        Body& SetAction(uint16_t value) { return SetU16(field::QUEUED_ACTION, value); }
        // PrevAction:AnimAction1
        uint16_t PrevAction() const { return U16(field::PREV_ACTION); }
        Body& SetPrevAction(uint16_t value) { return SetU16(field::PREV_ACTION, value); }
        uint16_t Underneath() const { return U16(field::SPRITE_UNDERNEATH); }
        Body& SetUnderneath(uint16_t value) { return SetU16(field::SPRITE_UNDERNEATH, value); }
        Body& SetStandingOn(const Body& below) { return SetUnderneath(below.UnderneathValue()); }
        Body& SetStandingOnNothing() { return SetUnderneath(0xFFFF); }
        uint8_t ChestIndex() const { return U8(field::CHEST_INDEX); }
        Body& SetChestIndex(uint8_t value) { return SetU8(field::CHEST_INDEX, value); }
        uint8_t CombatFlags() const { return U8(field::COMBAT_FLAGS); }
        Body& SetCombatFlags(uint8_t value) { return SetU8(field::COMBAT_FLAGS, value); }
        uint8_t FloorHeight() const { return U8(field::FLOOR_HEIGHT); }
        Body& SetFloorHeight(uint8_t value) { return SetU8(field::FLOOR_HEIGHT, value); }
        uint16_t Health() const { return U16(field::CURRENT_HEALTH); }
        Body& SetHealth(uint16_t value) { return SetU16(field::CURRENT_HEALTH, value); }
        uint16_t HitBoxZEnd() const { return U16(field::HITBOX_Z_END); }
        Body& SetHitBoxZEnd(uint16_t value) { return SetU16(field::HITBOX_Z_END, value); }
        // Parked by MoveSpriteOffscreen (enemyaicommon.asm:9-16): X and Y $7F
        Body& Park() { return SetCell(0x7F, 0x7F); }

    private:
        Ram* ram;
        uint32_t base;
    };

    class RamState
    {
    public:
        Ram ram;
        // The waiting entity (a5), counted from 0: Entity(self_entity)
        int self_entity = 0;

        // A loaded room of 15 entities with everything else zero, and nothing standing on anything
        // (SpriteUnderneath $FFFF, as the room load sets it: maps/loadroomsprites.asm:430)
        RamState()
        {
            for (int n = 0; n < ram::SPRITE_SLOTS; ++n)
            {
                Sprite(n).SetStandingOnNothing();
            }
            SetEntityCount(15);
        }

        static uint32_t SpriteBase(int n)
        {
            if (n < 0 || n >= ram::SPRITE_SLOTS)
            {
                throw std::out_of_range("sprite " + std::to_string(n) + " is not in the game's table (0-15)");
            }
            return ram::PLAYER_X + static_cast<uint32_t>(n) * ram::SPRITE_SIZE;
        }
        Body Sprite(int n)
        {
            return Body(ram, SpriteBase(n));
        }
        Body Player()
        {
            return Sprite(0);
        }
        Body Entity(int k)
        {
            return Sprite(k + 1);
        }
        Body Self()
        {
            return Entity(self_entity);
        }
        uint32_t SelfAddress() const
        {
            return SpriteBase(self_entity + 1);
        }

        // The room has `count` entities (0-15): the X word after the last is $FFFF, the end of
        // the list (loadroomsprites.asm:542-543); with 15 it is EndOfSpriteTable
        void SetEntityCount(int count)
        {
            if (count < 0 || count > 15)
            {
                throw std::out_of_range("entity count " + std::to_string(count));
            }
            ram.SetU16(ram::PLAYER_X + static_cast<uint32_t>(count + 1) * ram::SPRITE_SIZE, 0xFFFF);
        }

        // Flags: id >> 3 byte, id & 7 bit (macros.inc:122-153)
        bool Flag(int id) const
        {
            CheckFlag(id);
            return (ram.U8(ram::FLAGS + static_cast<uint32_t>(id >> 3)) >> (id & 7)) & 1;
        }
        void SetFlag(int id, bool value)
        {
            CheckFlag(id);
            const uint32_t address = ram::FLAGS + static_cast<uint32_t>(id >> 3);
            const uint8_t bit = static_cast<uint8_t>(1 << (id & 7));
            ram.SetU8(address, static_cast<uint8_t>(value ? (ram.U8(address) | bit) : (ram.U8(address) & ~bit)));
        }

        // The inventory nibble of an item: 0 never carried, else count + 1
        // (scriptfuncs_items.asm:1-6, 166-183: even ids in the low nibble, odd in the high)
        int ItemNibble(int item) const
        {
            const uint32_t address = ram::INVENTORY + static_cast<uint32_t>((item & 0x3F) >> 1);
            return (item & 1) ? ram.U8(address) >> 4 : ram.U8(address) & 15;
        }
        void SetItemNibble(int item, int nibble)
        {
            const uint32_t address = ram::INVENTORY + static_cast<uint32_t>((item & 0x3F) >> 1);
            const uint8_t byte = ram.U8(address);
            ram.SetU8(address, static_cast<uint8_t>((item & 1) ? ((byte & 0x0F) | ((nibble & 15) << 4))
                                                               : ((byte & 0xF0) | (nibble & 15))));
        }
        // -1: never carried
        void SetItemCount(int item, int count)
        {
            SetItemNibble(item, count + 1);
        }

        // g_ChestOpenFlags, as CheckIfChestOpened reads it (openchest.asm:24-32)
        bool ChestOpened(int index) const
        {
            return (ram.U8(ram::CHEST_OPEN_FLAGS + static_cast<uint32_t>((index & 0xFF) >> 3)) >> (index & 7)) & 1;
        }
        void SetChestOpened(int index, bool opened)
        {
            const uint32_t address = ram::CHEST_OPEN_FLAGS + static_cast<uint32_t>((index & 0xFF) >> 3);
            const uint8_t bit = static_cast<uint8_t>(1 << (index & 7));
            ram.SetU8(address, static_cast<uint8_t>(opened ? (ram.U8(address) | bit) : (ram.U8(address) & ~bit)));
        }

        uint16_t Playback() const { return ram.U16(ram::CONTROLLER_PLAYBACK); }
        void SetPlayback(uint16_t word) { ram.SetU16(ram::CONTROLLER_PLAYBACK, word); }
        uint16_t TriggerSprite2LastPos() const { return ram.U16(ram::TRIGGER_SPRITE2_LAST_POS); }
        void SetTriggerSprite2LastPos(uint16_t word) { ram.SetU16(ram::TRIGGER_SPRITE2_LAST_POS, word); }
        uint8_t PlayerHurtTimer() const { return ram.U8(ram::PLAYER_HURT_TIMER); }
        void SetPlayerHurtTimer(uint8_t value) { ram.SetU8(ram::PLAYER_HURT_TIMER, value); }
        uint8_t PlayerAnimation() const { return ram.U8(ram::PLAYER_ANIMATION); }
        void SetPlayerAnimation(uint8_t value) { ram.SetU8(ram::PLAYER_ANIMATION, value); }
        uint16_t SoundQueue(int slot) const { return ram.U16(ram::SOUND_QUEUE + static_cast<uint32_t>(slot) * 2); }
        void SetSoundQueue(int slot, uint16_t value) { ram.SetU16(ram::SOUND_QUEUE + static_cast<uint32_t>(slot) * 2, value); }

    private:
        static void CheckFlag(int id)
        {
            if (id < 0 || id >= ram::FLAG_BYTES * 8)
            {
                throw std::out_of_range("flag " + std::to_string(id));
            }
        }
    };

    // What a RAM byte is in the engine's terms, for mapping a run's reads and writes back
    struct RamLocation
    {
        enum class Kind
        {
            SPRITE,                   // `sprite` (0 the player), `entity` (sprite - 1, -1 for the player), `offset` in the slot
            SPRITE_LIST_END,          // EndOfSpriteTable: the X word after sprite 15
            FLAGS,                    // flags `first_id` to `first_id` + 7
            INVENTORY,                // items `first_id` (low nibble) and `first_id` + 1 (high nibble)
            CHEST_OPEN_FLAGS,         // chests `first_id` to `first_id` + 7
            SOUND_QUEUE,              // slot `offset` / 2
            CONTROLLER_PLAYBACK,      // offset 0: the input byte, 1: the timer
            TRIGGER_SPRITE2_LAST_POS, // offset 0: X, 1: Y
            PLAYER_HURT_TIMER,
            PLAYER_ANIMATION,
            OTHER                     // nothing the engine-facing state names
        };
        Kind kind = Kind::OTHER;
        int sprite = -1;
        int entity = -1;
        int first_id = -1;
        uint32_t offset = 0;
    };

    inline RamLocation Locate(uint32_t address)
    {
        address &= 0xFFFFFF;
        RamLocation at;
        using Kind = RamLocation::Kind;
        auto in = [&](uint32_t start, uint32_t size) {
            if (address >= start && address < start + size)
            {
                at.offset = address - start;
                return true;
            }
            return false;
        };
        if (in(ram::PLAYER_X, ram::SPRITE_SLOTS * ram::SPRITE_SIZE))
        {
            at.kind = Kind::SPRITE;
            at.sprite = static_cast<int>(at.offset / ram::SPRITE_SIZE);
            at.entity = at.sprite - 1;
            at.offset %= ram::SPRITE_SIZE;
        }
        else if (in(ram::END_OF_SPRITE_TABLE, 2))
        {
            at.kind = Kind::SPRITE_LIST_END;
        }
        else if (in(ram::FLAGS, ram::FLAG_BYTES))
        {
            at.kind = Kind::FLAGS;
            at.first_id = static_cast<int>(at.offset * 8);
        }
        else if (in(ram::INVENTORY, ram::INVENTORY_BYTES))
        {
            at.kind = Kind::INVENTORY;
            at.first_id = static_cast<int>(at.offset * 2);
        }
        else if (in(ram::CHEST_OPEN_FLAGS, ram::CHEST_BYTES))
        {
            at.kind = Kind::CHEST_OPEN_FLAGS;
            at.first_id = static_cast<int>(at.offset * 8);
        }
        else if (in(ram::SOUND_QUEUE, ram::SOUND_QUEUE_WORDS * 2))
        {
            at.kind = Kind::SOUND_QUEUE;
        }
        else if (in(ram::CONTROLLER_PLAYBACK, 2))
        {
            at.kind = Kind::CONTROLLER_PLAYBACK;
        }
        else if (in(ram::TRIGGER_SPRITE2_LAST_POS, 2))
        {
            at.kind = Kind::TRIGGER_SPRITE2_LAST_POS;
        }
        else if (in(ram::PLAYER_HURT_TIMER, 1))
        {
            at.kind = Kind::PLAYER_HURT_TIMER;
        }
        else if (in(ram::PLAYER_ANIMATION, 1))
        {
            at.kind = Kind::PLAYER_ANIMATION;
        }
        else
        {
            at.offset = 0;
        }
        return at;
    }

    // The game-state name of a RAM byte, for reports: "Sprite3.StateFlags (entity 2)",
    // "g_Flags+$15", "g_Inventory+$0F (items $1E/$1F)", ...
    inline std::string Symbol(uint32_t address)
    {
        address &= 0xFFFFFF;
        char buffer[96];
        if (address >= ram::PLAYER_X && address < ram::END_OF_SPRITE_TABLE)
        {
            const uint32_t slot = (address - ram::PLAYER_X) / ram::SPRITE_SIZE;
            const uint32_t offset = (address - ram::PLAYER_X) % ram::SPRITE_SIZE;
            // The field's name, and the byte within it after its first
            const std::string name = field::NameAt(offset);
            uint32_t first = offset;
            while (first > 0 && std::string(field::NameAt(first - 1)) == name)
            {
                --first;
            }
            const std::string suffix = offset == first ? "" : "+" + std::to_string(offset - first);
            if (slot == 0)
            {
                return "Player." + name + suffix;
            }
            std::snprintf(buffer, sizeof(buffer), "Sprite%u.%s%s (entity %u)", slot, name.c_str(), suffix.c_str(), slot - 1);
            return buffer;
        }
        struct Region
        {
            uint32_t start, size;
            const char* name;
        };
        static const Region regions[] = {{ram::SOUND_QUEUE, 8, "g_SoundQueue"},
                                         {ram::FLAGS, ram::FLAG_BYTES, "g_Flags"},
                                         {ram::INVENTORY, 0x40, "g_Inventory"},
                                         {ram::CHEST_OPEN_FLAGS, 0x40, "g_ChestOpenFlags"},
                                         {ram::PLAYER_HURT_TIMER, 1, "g_PlayerHurtTimer"},
                                         {ram::PLAYER_ANIMATION, 1, "g_PlayerAnimation"},
                                         {ram::CONTROLLER_PLAYBACK, 1, "g_ControllerPlayback"},
                                         {ram::CONTROLLER_PLAYBACK_TIMER, 1, "g_ControllerPlaybackTimer"},
                                         {ram::TRIGGER_SPRITE2_LAST_POS, 2, "g_TriggerSprite2LastPos"},
                                         {ram::END_OF_SPRITE_TABLE, 2, "EndOfSpriteTable"}};
        for (const Region& r : regions)
        {
            if (address >= r.start && address < r.start + r.size)
            {
                if (address == r.start)
                {
                    return r.name;
                }
                std::snprintf(buffer, sizeof(buffer), "%s+$%02X", r.name, address - r.start);
                std::string text = buffer;
                if (r.start == ram::FLAGS)
                {
                    const uint32_t byte = address - r.start;
                    std::snprintf(buffer, sizeof(buffer), " (flags $%03X-$%03X)", byte * 8, byte * 8 + 7);
                    text += buffer;
                }
                return text;
            }
        }
        std::snprintf(buffer, sizeof(buffer), "RAM $%06X", address);
        return buffer;
    }

    // The flags that differ between two states: (id, value in `after`)
    inline std::vector<std::pair<int, bool>> FlagChanges(const RamState& before, const RamState& after)
    {
        std::vector<std::pair<int, bool>> changes;
        for (int id = 0; id < ram::FLAG_BYTES * 8; ++id)
        {
            if (before.Flag(id) != after.Flag(id))
            {
                changes.emplace_back(id, after.Flag(id));
            }
        }
        return changes;
    }
} // namespace cond_oracle
