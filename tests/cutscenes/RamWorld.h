// tests/cutscenes/RamWorld.h: a cutscene::World over the game's RAM as the 68000 sees it (64 KB at
// $FF0000, big-endian), its addresses the disassembly's (liblandstalker's baked symbols: Player_X,
// Sprite1_X, g_Flags, the g_ names; the entity fields' offsets). The runner tests use it as their fake
// world; the ROM oracle runs the game's code on the same bytes. Events are recorded, and answered by
// on_event (frames 0 by default).
#pragma once

#include "cutscenes/CutsceneRunner.h"

#include <landstalker/cutscenes/CutsceneCode.h>

#include <cstdint>
#include <functional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace cutscene_test
{
inline uint32_t Symbol(const std::string& name)
{
    const auto v = Landstalker::Cutscenes::Symbol(name);
    if (!v)
    {
        throw std::runtime_error("no symbol " + name);
    }
    return static_cast<uint32_t>(*v);
}

class RamWorld : public cutscene::World
{
public:
    static constexpr uint32_t RAM_BASE = 0xFF0000;

    std::vector<uint8_t> ram = std::vector<uint8_t>(0x10000, 0);
    uint32_t self = 0;                 // a5: the caller's struct
    std::set<std::string> unsupported; // Events Supports refuses
    // Fields SupportsField refuses (entity.inc names), and those SupportsPlayerField refuses beside them
    std::set<std::string> unkept_fields, unkept_player_fields;
    std::set<std::string> unread_player_fields; // Those SupportsPlayerRead refuses
    struct Recorded
    {
        std::string name;
        std::string operand;
    };
    std::vector<Recorded> events;
    std::function<cutscene::EventResult(std::string_view, const cutscene::Value&)> on_event;

    RamWorld() { self = Symbol("Sprite1_X"); }

    uint32_t Read(uint32_t address, int size) const
    {
        uint32_t v = 0;
        for (int k = 0; k < size; ++k)
        {
            v = (v << 8) | ram[(address + static_cast<uint32_t>(k)) & 0xFFFF];
        }
        return v;
    }
    void Write(uint32_t address, int size, uint32_t value)
    {
        for (int k = size - 1; k >= 0; --k)
        {
            ram[(address + static_cast<uint32_t>(k)) & 0xFFFF] = static_cast<uint8_t>(value & 0xFF);
            value >>= 8;
        }
    }
    uint32_t Base(const cutscene::Entity& e) const
    {
        switch (e.kind)
        {
        case cutscene::Entity::Kind::SELF: return self;
        case cutscene::Entity::Kind::PLAYER: return Symbol("Player_X");
        case cutscene::Entity::Kind::SLOT: return Symbol("Sprite1_X") + 0x80u * static_cast<uint32_t>(e.slot);
        case cutscene::Entity::Kind::TALKER: return Read(Symbol("g_TalkingSprite"), 4);
        }
        return 0;
    }

    uint32_t ReadField(const cutscene::Entity& e, std::string_view field, int size) override
    {
        return Read(Base(e) + Symbol(std::string(field)), size);
    }
    void WriteField(const cutscene::Entity& e, std::string_view field, int size, uint32_t value) override
    {
        Write(Base(e) + Symbol(std::string(field)), size, value);
    }
    uint32_t ReadVar(std::string_view name, int size) override { return Read(Symbol(std::string(name)), size); }
    void WriteVar(std::string_view name, int size, uint32_t value) override { Write(Symbol(std::string(name)), size, value); }
    uint8_t ReadFlagByte(int byte) override { return static_cast<uint8_t>(Read(Symbol("g_Flags") + static_cast<uint32_t>(byte), 1)); }
    void WriteFlagByte(int byte, uint8_t value) override { Write(Symbol("g_Flags") + static_cast<uint32_t>(byte), 1, value); }
    bool Supports(std::string_view event) const override { return !unsupported.count(std::string(event)); }
    bool SupportsField(std::string_view field) const override { return !unkept_fields.count(std::string(field)); }
    bool SupportsPlayerField(std::string_view field) const override
    {
        return SupportsField(field) && !unkept_player_fields.count(std::string(field));
    }
    bool SupportsPlayerRead(std::string_view field) const override { return !unread_player_fields.count(std::string(field)); }
    cutscene::EventResult Event(std::string_view event, const cutscene::Value& operand) override
    {
        events.push_back({std::string(event), Landstalker::Cutscenes::FlowText(operand)});
        return on_event ? on_event(event, operand) : cutscene::EventResult{};
    }
};
} // namespace cutscene_test
