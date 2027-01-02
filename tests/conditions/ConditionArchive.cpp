// The WaitForCondition conditions of assets archives (entities/behaviours/conditions/,
// docs/assets_format.md) as the engine reads them (AssetSource, ConditionFiles.h, into
// conditions/ConditionData.h's Cond::ConditionSet), and what each means against the release's own
// code:
//   - each archive's behaviours load with their conditions: 140, ids 0-139 ($8C-$90 are the game's
//     dead entries), none in Lua, and every archive given holds the same set;
//   - with --golden DIR (liblandstalker's tests/data/conditions), each archive's files equal the
//     reviewed golden files byte for byte;
//   - the engine refuses a broken set, naming the file (a malformed file, a missing one, a
//     misnumbered one, a repeated name, a wait on a condition without a file, a flag or an item past
//     the game state's), and takes a Lua condition as data;
//   - with --rom ROM after an archive, each condition evaluated over the game's RAM by what
//     docs/assets_format.md says it means (RamWorld.h) agrees with that release's handler run by the
//     68000 oracle (m68k/ConditionOracle.h) on the oracle's generated states (m68k/Generators.h):
//     met or not, every RAM byte written, and the sounds queued.
//
//   condition_archive_test [--quick] [--golden DIR] [--id N] ARCHIVE [--rom ROM] [ARCHIVE [--rom ROM]...]
//
// The archives and ROMs are the user's, given as arguments: not run by ctest. Exits 0 when every
// check passes.

#include "ArchiveOverlay.h"
#include "RamWorld.h"
#include "m68k/ConditionOracle.h"
#include "m68k/Generators.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

using namespace cond_oracle;

namespace {

int g_failures = 0;
int g_checks = 0;

void Expect(bool ok, const std::string& what)
{
    ++g_checks;
    if (!ok)
    {
        ++g_failures;
        std::cout << "FAIL " << what << "\n";
    }
}

bool Contains(const std::string& s, const std::string& part)
{
    return s.find(part) != std::string::npos;
}

std::string Hex(uint32_t v)
{
    std::ostringstream ss;
    ss << "$" << std::hex << std::uppercase << v;
    return ss.str();
}

std::string ReadFile(const std::filesystem::path& path)
{
    std::ifstream f(path, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

const char* const FOLDER = "entities/behaviours/conditions/";

std::string FileName(int id)
{
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "Condition%03d.yaml", id);
    return buffer;
}

// The archive opens with its conditions
std::shared_ptr<const BehaviourData> Behaviours(const std::filesystem::path& zip, const std::string& what)
{
    const auto assets = ArchiveOverlay::Open(zip);
    const auto behaviours = assets->GetBehaviours();
    Expect(behaviours != nullptr, what + ": the behaviours don't load: " + assets->GetBehavioursError());
    return behaviours;
}

// What the engine says when it reads the archive with changes: "" if its behaviours load
std::string Refusal(const std::filesystem::path& zip, ArchiveOverlay::Changes changes)
{
    const auto assets = ArchiveOverlay::Open(zip, std::move(changes));
    return assets->GetBehaviours() ? std::string() : assets->GetBehavioursError();
}

std::string Text(const std::filesystem::path& zip, const std::string& path)
{
    ZipFiles files(zip);
    const auto bytes = files.Read(path);
    return bytes ? std::string(bytes->begin(), bytes->end()) : std::string();
}

void CheckRefusals(const std::filesystem::path& zip)
{
    const std::string index = Text(zip, std::string(FOLDER) + "conditions.yaml");
    const std::string seven = Text(zip, std::string(FOLDER) + FileName(7));
    const auto refused = [&](const std::string& what, ArchiveOverlay::Changes changes, std::vector<std::string> parts)
    {
        const std::string why = Refusal(zip, std::move(changes));
        bool says = !why.empty();
        for (const auto& part : parts)
        {
            says = says && Contains(why, part);
        }
        Expect(says, "refuses " + what + ": got '" + why + "'");
        std::cout << "  refused " << what << ": " << why.substr(0, why.find('\n')) << "\n";
    };
    const std::string path7 = std::string(FOLDER) + FileName(7);
    refused("an unknown key", {{path7, seven + "Colour: red\n"}}, {"Condition007.yaml", "Colour"});
    refused("a value out of its field's range", {{path7, "Index: 7\nName: PlayerJustOutsideMassan\nTest:\n  player: {sub_y: 16}\n"}},
        {"Condition007.yaml", "sub_y"});
    refused("a missing file", {{path7, std::nullopt}}, {"Condition007.yaml"});
    refused("a file whose Index isn't its own", {{path7, "Index: 8\nName: PlayerJustOutsideMassan\nTest:\n  player: {y: 0x0F}\n"}},
        {"Condition007.yaml", "Index"});
    refused("a repeated Name", {{path7, "Index: 7\nName: SomethingStandsOnMe\nTest:\n  player: {y: 0x0F}\n"}},
        {"SomethingStandsOnMe"});
    // $01 is waited on by 126 scripts: taken out of the index and the folder
    {
        std::string less = index;
        const auto at = less.find("  - Condition001\n");
        Expect(at != std::string::npos, "the index lists Condition001");
        less.erase(at, std::string("  - Condition001\n").size());
        refused("a wait on a condition with no file", {{std::string(FOLDER) + "conditions.yaml", less}, {std::string(FOLDER) + FileName(1), std::nullopt}},
            {"WaitForCondition", "condition 1,", "Condition"});
    }
    refused("a flag past the game state's", {{path7, "Index: 7\nName: PlayerJustOutsideMassan\nTest:\n  flags: {set: [0x1FFF]}\n"}},
        {"Condition007.yaml", "flag 8191", "state/state.yaml"});
    refused("an item past the inventory's", {{path7, "Index: 7\nName: PlayerJustOutsideMassan\nTest:\n  item: {id: 0xFF, carried: true}\n"}},
        {"Condition007.yaml", "item 255", "state/state.yaml"});
    refused("a set flag past the game state's", {{path7, "Index: 7\nName: PlayerJustOutsideMassan\nTest:\n  player: {y: 0x0F}\nThen:\n  - set_flag: 0x1000\n"}},
        {"Condition007.yaml", "flag 4096"});

    // A new condition, and one in Lua, are data the engine takes
    {
        const std::string added = index + "  - Condition200\n  - Condition201\n";
        const auto assets = ArchiveOverlay::Open(zip, {{std::string(FOLDER) + "conditions.yaml", added},
            {std::string(FOLDER) + FileName(200), "Index: 200\nName: PlayerBesideMe\nTest:\n  player: {x: [self.x-1, self.x+1], y: [self.y-1, self.y+1]}\n"},
            {std::string(FOLDER) + FileName(201), "Index: 201\nName: FromLua\nLua: |\n  return true\n"}});
        const auto b = assets->GetBehaviours();
        Expect(b != nullptr, "takes a new condition and a Lua one: " + assets->GetBehavioursError());
        if (b)
        {
            Expect(b->conditions.conditions.size() == 142, "142 conditions with the two added");
            const Cond::Condition* lua = b->conditions.Find(201);
            Expect(lua && lua->lua && *lua->lua == "return true\n" && lua->cases.empty(), "Condition201 is Lua: return true");
            const Cond::Condition* beside = b->conditions.Find(200);
            Expect(beside && beside->cases.size() == 1 && beside->cases[0].when.kind == Cond::Test::Kind::PLAYER &&
                       beside->cases[0].when.fields.size() == 2 &&
                       beside->cases[0].when.fields[0].comparison.operands[0].kind == Cond::Operand::Kind::REFERENCE &&
                       beside->cases[0].when.fields[0].comparison.operands[0].reference.offset == -1,
                "Condition200 reads self.x-1");
        }
    }
}

// The generated state, made one the engine can hold: SpriteUnderneath is $FFFF or a sprite's
// offset (the room load and FindSpritesUnderneath write no other value), SubX and SubY are 0-15 (a
// position within its cell: the engine's centre & 15), and the player is never the list's end
// marker
void Representable(RamState& s)
{
    for (int n = 0; n < ram::SPRITE_SLOTS; ++n)
    {
        Body b = s.Sprite(n);
        b.SetSub(static_cast<uint8_t>(b.SubX() & 15), static_cast<uint8_t>(b.SubY() & 15));
        const uint16_t w = b.Underneath();
        if (w & 0x8000)
        {
            b.SetUnderneath(0xFFFF);
        }
        else
        {
            b.SetUnderneath(static_cast<uint16_t>(std::min<uint32_t>(w / ram::SPRITE_SIZE, ram::SPRITE_SLOTS - 1) * ram::SPRITE_SIZE));
        }
    }
    s.Player().SetU8(field::X, static_cast<uint8_t>(s.Player().X() & 0x7F));
}

struct Totals
{
    uint64_t states = 0;
    uint64_t met = 0;
    uint64_t skipped = 0;
    int conditions = 0;
    int differing = 0;
};

// One condition against the release's handler on the generated states
void CompareWithCode(const Oracle& oracle, const Cond::Condition& condition, const GeneratorOptions& options, Totals& totals)
{
    uint64_t states = 0, met = 0, not_met = 0, skipped = 0, differences = 0;
    std::string first;
    GenerateStates(oracle, condition.id, options, [&](Phase phase, const RamState& generated, const Result&)
    {
        RamState state = generated;
        Representable(state);
        RamState mine = state;
        ram_world::Outcome outcome;
        try
        {
            outcome = ram_world::Run(condition, mine);
        }
        catch (const ram_world::Unrepresentable&)
        {
            ++skipped;
            return;
        }
        const Result r = oracle.Run(condition.id, state);
        RamState code = state;
        std::vector<int> sounds;
        for (const RamWrite& w : r.writes)
        {
            if (w.by_sound_trap)
            {
                continue;
            }
            for (int i = 0; i < w.size; ++i)
            {
                code.ram.SetU8(w.address + static_cast<uint32_t>(i), static_cast<uint8_t>(w.new_value >> (8 * (w.size - 1 - i))));
            }
        }
        for (const QueuedSound& s : r.sounds)
        {
            sounds.push_back(s.id);
        }
        ++states;
        (r.met ? met : not_met) += 1;
        std::string why;
        if (r.met != outcome.met)
        {
            why += std::string(" the code is ") + (r.met ? "met" : "not met") + ", the file " + (outcome.met ? "met" : "not met") + ";";
        }
        if (sounds != outcome.sounds)
        {
            why += " the sounds differ (code " + std::to_string(sounds.size()) + ", file " + std::to_string(outcome.sounds.size()) + ");";
        }
        if (!(code.ram == mine.ram))
        {
            int shown = 0;
            for (uint32_t a = ram::BASE; a < ram::BASE + ram::SIZE && shown < 4; ++a)
            {
                if (code.ram.U8(a) != mine.ram.U8(a))
                {
                    why += " " + Symbol(a) + " code " + Hex(code.ram.U8(a)) + " file " + Hex(mine.ram.U8(a)) + ";";
                    ++shown;
                }
            }
        }
        if (!why.empty())
        {
            ++differences;
            if (first.empty())
            {
                first = std::string(PhaseName(phase)) + " state (waiter " + std::to_string(state.self_entity) + "):" + why;
            }
        }
    });
    totals.states += states;
    totals.met += met;
    totals.skipped += skipped;
    ++totals.conditions;
    Expect(differences == 0, oracle.Release() + " condition " + std::to_string(condition.id) + " (" + condition.name + "): " +
        std::to_string(differences) + " of " + std::to_string(states) + " states differ from the code, the first: " + first);
    Expect(met > 0 && not_met > 0, oracle.Release() + " condition " + std::to_string(condition.id) + " (" + condition.name +
        ") seen met " + std::to_string(met) + " and not met " + std::to_string(not_met) + " times: both are needed");
    totals.differing += differences != 0;
}

} // namespace

int main(int argc, char** argv)
{
    struct Input
    {
        std::filesystem::path archive;
        std::optional<std::filesystem::path> rom;
    };
    std::vector<Input> inputs;
    std::optional<std::filesystem::path> golden;
    std::optional<int> only;
    GeneratorOptions options;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        const auto value = [&]() -> std::string
        {
            if (i + 1 >= argc)
            {
                std::cerr << arg << " needs a value\n";
                std::exit(2);
            }
            return argv[++i];
        };
        if (arg == "--quick")
        {
            options.random_states = 200;
            options.fuzz_iterations = 2000;
            options.boundary_corpus = 4;
        }
        else if (arg == "--golden")
        {
            golden = value();
        }
        else if (arg == "--id")
        {
            only = std::stoi(value(), nullptr, 0);
        }
        else if (arg == "--rom")
        {
            if (inputs.empty())
            {
                std::cerr << "--rom follows the archive it was exported from\n";
                return 2;
            }
            inputs.back().rom = value();
        }
        else
        {
            inputs.push_back({arg, std::nullopt});
        }
    }
    if (inputs.empty())
    {
        std::cerr << "usage: condition_archive_test [--quick] [--golden DIR] [--id N] ARCHIVE [--rom ROM] [ARCHIVE [--rom ROM]...]\n";
        return 2;
    }

    std::optional<Cond::ConditionSet> first;
    for (const Input& input : inputs)
    {
        const std::string name = input.archive.filename().string();
        std::cout << name << ":\n";
        const auto behaviours = Behaviours(input.archive, name);
        if (!behaviours)
        {
            continue;
        }
        const Cond::ConditionSet& set = behaviours->conditions;
        Expect(set.conditions.size() == 140, name + ": " + std::to_string(set.conditions.size()) + " conditions, not 140");
        Expect(!set.conditions.empty() && set.conditions.cbegin()->first == 0 && set.conditions.crbegin()->first == 139,
            name + ": the ids aren't 0-139");
        int cases = 0, actions = 0, with_memory = 0, lua = 0;
        for (const auto& [id, c] : set.conditions)
        {
            Expect(c.id == id, name + ": condition " + std::to_string(id) + " holds id " + std::to_string(c.id));
            cases += static_cast<int>(c.cases.size());
            for (const auto& k : c.cases)
            {
                actions += static_cast<int>(k.actions.size());
            }
            with_memory += !c.memory.empty();
            lua += c.lua.has_value();
        }
        Expect(with_memory == 1 && lua == 0, name + ": one condition keeps memory ($74), none is Lua");
        std::cout << "  " << set.conditions.size() << " conditions, " << cases << " cases, " << actions << " actions, " << with_memory
                  << " with memory\n";
        if (!first)
        {
            first = set;
            CheckRefusals(input.archive);
        }
        else
        {
            Expect(set == *first, name + "'s conditions differ from " + inputs.front().archive.filename().string() + "'s");
        }
        if (golden)
        {
            int compared = 0;
            for (const auto& entry : std::filesystem::directory_iterator(*golden))
            {
                const std::string file = entry.path().filename().string();
                Expect(Text(input.archive, std::string(FOLDER) + file) == ReadFile(entry.path()), name + ": " + file + " isn't the golden file");
                ++compared;
            }
            Expect(compared == 141, "the golden directory holds " + std::to_string(compared) + " files, not 141");
            std::cout << "  " << compared << " files equal the golden set\n";
        }
        if (input.rom)
        {
            const Oracle oracle(LoadRom(input.rom->string()), input.rom->stem().string());
            Totals totals;
            for (const auto& [id, c] : set.conditions)
            {
                if (!only || *only == id)
                {
                    CompareWithCode(oracle, c, options, totals);
                }
            }
            std::cout << "  against " << input.rom->filename().string() << "'s code: " << totals.conditions << " conditions, " << totals.states
                      << " states (" << totals.met << " met), " << totals.skipped << " the engine can't hold skipped, " << totals.differing
                      << " conditions differing\n";
        }
    }
    std::cout << (g_checks - g_failures) << "/" << g_checks << " checks passed\n";
    return g_failures == 0 ? 0 : 1;
}
