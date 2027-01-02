// tests/dialogue/DialogueWorld.h: what the dialogue oracles share of the engine's side and the game's
// RAM: ram.inc's equates, a ROM's bytes, and a ScriptWorld made from a case (its sprites, its room's
// characters, its music's ready byte) over the archive's voices and prices. Used by dialogue_oracle
// (DialogueOracle.cpp) and printer_oracle (PrinterOracle.cpp).
#pragma once

#include "dialogue/DialogueCode.h"
#include "dialogue/ScriptRunner.h"

#include "AssetSource.h"
#include "GameRandom.h"

#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace dialogue_oracle
{
using dialogue_code::SET_PIECE_FRAMES;

// ram.inc's equates (every release's)
constexpr uint32_t RNG = 0xFF0FAA, FLAGS = 0xFF1000, INVENTORY = 0xFF1040, SPEAKER_SLOT = 0xFF1141, STATUS = 0xFF1146,
                   TALK_SFX = 0xFF1154, BGM = 0xFF1156, TEXT_ITEMS = 0xFF1196, CURRENT_ROOM = 0xFF1204, ORIGINAL_ROOM = 0xFF1206,
                   GOLD = 0xFF120E, NUMBER = 0xFF1878, TEXTBOX_STATE = 0xFF1902, SHOP_ITEM = 0xFF1903, YES_NO = 0xFF1904,
                   PROGRESS = 0xFF1906, PROGRESS_FLOOR = 0xFF190E, SPEAKER = 0xFF1924, PENDING_CUTSCENE = 0xFF1926,
                   HEALTH = 0xFF543E, MAX_HEALTH = 0xFF547E, SPRITE1 = 0xFF5480, Z80_READY = 0xA01303;
constexpr uint32_t SPRITE_SIZE = 0x80, INTERACT_FLAGS = 0x0C, DIALOGUE = 0x3A;
constexpr int IF_TALKABLE = 4, SPRITES = 15;
constexpr int FLAG_BYTES = 0x40;
constexpr uint32_t RETURN_SENTINEL = 0xF00000;
constexpr long MAX_STEPS = 4000000;
// No LifestockSoldFlags entry has this room (g_CurrentRoom): GetItem's Life Stock sets no flag
constexpr uint16_t NO_SOLD_FLAG_ROOM = 0x7FF;

inline std::vector<uint8_t> LoadRom(const std::string& path)
{
    std::ifstream file(path, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

inline std::string Hex(uint32_t v)
{
    char b[16];
    std::snprintf(b, sizeof(b), "$%X", v);
    return b;
}

class OracleWorld : public dialogue::ScriptWorld
{
public:
    std::shared_ptr<GameState> state;
    dialogue::ScriptRam ram;
    uint8_t bgm = 0;
    int ready_every = 1;
    int reads = 0;
    std::optional<std::vector<uint16_t>> characters;
    struct Sprite
    {
        bool talkable = false;
        uint8_t slot = 0;
        uint16_t sprite = 0;
    };
    std::vector<Sprite> sprites;
    const AssetSource* assets = nullptr;
    GameRandom rng;
    std::vector<uint16_t> sounds;
    dialogue::Capabilities capabilities = dialogue::AllCapabilities();

    GameState& State() override { return *state; }
    dialogue::ScriptRam& Ram() override { return ram; }
    void Sound(uint16_t command) override { sounds.push_back(command); }
    uint8_t Bgm() const override { return bgm; }
    bool MusicReady() override { return (++reads % ready_every) == 0; }
    std::optional<std::vector<uint16_t>> RoomCharacters() override { return characters; }
    std::optional<uint8_t> SpeakerSprite(uint8_t slot) override
    {
        for (const Sprite& s : sprites)
        {
            if (s.talkable && s.slot == slot) return static_cast<uint8_t>(s.sprite & 0xFF);
        }
        return std::nullopt;
    }
    uint8_t SpriteTalkSfx(uint8_t sprite) override
    {
        const auto& types = assets->GetEntityTypes();
        const auto t = types.find(sprite);
        return t != types.end() ? t->second.talk_sfx : 0;
    }
    uint8_t SpecialCharacterSfx(uint16_t index) override { return assets->GetTalkSoundEffect(static_cast<uint16_t>(1000 + index)); }
    uint16_t Random(uint16_t range) override { return static_cast<uint16_t>(rng.Next(range)); }
    uint16_t ItemPrice(uint8_t item) override
    {
        const auto& types = assets->GetEntityTypes();
        // GetItemProperties: the id & the release's mask
        const auto mask = assets->GetActionRules().shop.item_mask;
        const auto t = types.find(static_cast<uint16_t>(assets->GetEntitySpawnRules().first_item_type + (item & mask)));
        return t != types.end() && t->second.item_properties ? t->second.item_properties->price : 0;
    }
    std::optional<uint16_t> LifeStockSoldFlag() override { return std::nullopt; }
    dialogue::Capabilities GetCapabilities() const override { return capabilities; }
    int spellbook_frames = SET_PIECE_FRAMES; // dialogue_oracle's: the archive's effect's
    bool StepSetPiece(const dialogue::SetPiece& piece, int frame) override
    {
        return frame < (piece.kind == dialogue::SetPiece::Kind::SPELLBOOK ? spellbook_frames : SET_PIECE_FRAMES);
    }
};
} // namespace dialogue_oracle
