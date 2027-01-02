#include "cutscenes/CutsceneRunner.h"

#include <landstalker/cutscenes/CutsceneCode.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>
#include <memory>
#include <mutex>

namespace cutscene
{
namespace Cs = Landstalker::Cutscenes;

namespace
{
    uint32_t Mask(int size)
    {
        return size == 1 ? 0xFFu : size == 2 ? 0xFFFFu : 0xFFFFFFFFu;
    }
    // A written immediate's size: 2, 4 or 8 hex digits a byte, a word or a long; 0 for a decimal
    int DigitsSize(const Value& v)
    {
        if (!v.IsInt() || v.base != 16)
        {
            return 0;
        }
        return v.digits <= 2 ? 1 : v.digits <= 4 ? 2 : 4;
    }
    std::string Upper(std::string_view s)
    {
        std::string out(s);
        for (char& c : out)
        {
            c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        }
        return out;
    }
    // A snake_case RAM key as its g_ name: friday_animation1 -> g_FridayAnimation1
    std::string VarName(std::string_view key)
    {
        std::string out = "g_";
        bool up = true;
        for (char c : key)
        {
            if (c == '_')
            {
                up = true;
                continue;
            }
            out += up ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c;
            up = false;
        }
        return out;
    }
    std::optional<int64_t> Sym(const std::string& name)
    {
        return Cs::Symbol(name);
    }

    // The fields the files name, with the size a store of a {local} or a decimal has (the code's)
    struct Plain
    {
        const char* key;
        const char* field;
        int size;
    };
    constexpr Plain PLAIN[] = {
        {"x", "X", 1}, {"y", "Y", 1}, {"cell", "X", 2}, {"sub", "SubX", 2}, {"sub_x", "SubX", 1}, {"sub_y", "SubY", 1},
        {"rotation", "RotationAndSize", 1}, {"height", "Height", 1}, {"tile_source", "TileSource", 1}, {"state_flags", "StateFlags", 1},
        {"speed", "Speed", 1}, {"anim_ctrl", "AnimCtrl", 1}, {"sprite_graphic", "SpriteGraphic", 1}, {"interact_flags", "InteractFlags", 1},
        {"anim_phase", "AnimPhase", 1}, {"z", "Z", 2}, {"centre_x", "CentreX", 2}, {"centre_y", "CentreY", 2},
        {"hit_box_x_start", "HitBoxXStart", 2}, {"hit_box_x_end", "HitBoxXEnd", 2}, {"hit_box_y_start", "HitBoxYStart", 2},
        {"hit_box_y_end", "HitBoxYEnd", 2}, {"fall_rate", "FallRate", 1}, {"jump_rate", "JumpRate", 1}, {"ground_height", "GroundHeight", 2},
        {"ground_type", "GroundType", 1}, {"anim", "AnimationIndex", 2}, {"frame", "AnimationFrame", 2},
        {"animation_frame1", "AnimationFrame1", 1}, {"animation_index1", "AnimationIndex1", 1}, {"behaviour_word", "BehavParam", 2},
        {"behav_param", "BehavParam", 1}, {"behav_cmd", "BehavCmd", 1}, {"queued_action", "QueuedAction", 2}, {"action1", "Action1", 1},
        {"prev_action", "PrevAction", 2}, {"anim_action1", "AnimAction1", 1}, {"combat_flags", "CombatFlags", 1},
        {"sprite_type", "SpriteType", 1}, {"attack_strength", "AttackStrength", 2}, {"health", "CurrentHealth", 2},
        {"render_flags", "RenderFlags", 1}, {"init_interact_flags", "InitInteractFlags", 1}, {"hit_box_z_end", "HitBoxZEnd", 2},
        {"temp_health", "TempHealth", 2}, {"repeat_count", "RepeatCount", 1}, {"anim_flags", "AnimFlags", 1}, {"init_x", "InitX", 1},
        {"init_y", "InitY", 1}, {"init_z", "InitZ", 2}, {"dialogue", "Dialogue", 1}, {"max_health", "MaxHealth", 2},
    };
    // The player's own RAM, written as player keys
    struct PlayerVar
    {
        const char* key;
        const char* var;
    };
    constexpr PlayerVar PLAYER_VARS[] = {
        {"hurt_timer", "g_PlayerHurtTimer"}, {"pending_hit", "g_PlayerPendingHit"}, {"special_animation", "g_PlayerAnimation"}};
    // Bit keys: the key's prefix, the disassembly's bit names' prefix and the field (byte operations)
    struct BitGroup
    {
        const char* key_prefix;
        const char* symbol_prefix;
        const char* field;
    };
    constexpr BitGroup BIT_GROUPS[] = {
        {"init_", "IF_", "InitInteractFlags"}, {"previous_", "ACTBH_", "PrevAction"}, {"previous_", "ACTB_", "AnimAction1"},
        {"", "IF_", "InteractFlags"}, {"", "RF_", "RenderFlags"}, {"", "CF_", "CombatFlags"}, {"", "AC_", "AnimCtrl"},
        {"", "ACTBH_", "QueuedAction"}, {"", "ACTB_", "Action1"}, {"", "SF_", "StateFlags"}, {"", "AF_", "AnimFlags"},
        {"", "MDF_", "MovedDirFlags"}, {"", "FALLR_", "FallRate"}};
    // The top-level RAM keys
    struct TopVar
    {
        const char* key;
        const char* var;
        int size;
        const char* bits; // Their bits' names' prefix
    };
    constexpr TopVar TOP_VARS[] = {
        {"status", "g_PlayerStatus", 1, "STATUS_"}, {"locks", "g_LockPlayerActions", 1, "LPA_"}, {"number", "g_PrintNumericDwordValue", 4, ""},
        {"music", "g_BGM", 1, ""}, {"room", "g_CurrentRoom", 2, ""}, {"original_room", "g_OriginalRoom", 2, ""}};

    struct FieldTable
    {
        std::mutex lock;
        std::map<std::string, std::unique_ptr<FieldSpec>, std::less<>> found;
    };
    FieldTable& Fields()
    {
        static FieldTable table;
        return table;
    }
    std::unique_ptr<FieldSpec> MakeField(std::string_view key)
    {
        for (const Plain& p : PLAIN)
        {
            if (key == p.key)
            {
                return std::make_unique<FieldSpec>(FieldSpec{p.key, p.field, p.size, -1, {}});
            }
        }
        for (const PlayerVar& p : PLAYER_VARS)
        {
            if (key == p.key)
            {
                return std::make_unique<FieldSpec>(FieldSpec{p.key, {}, 1, -1, p.var});
            }
        }
        // <field>_bit<n>: a bit with no name
        const std::size_t at = key.rfind("_bit");
        if (at != std::string_view::npos && at + 4 < key.size() && std::all_of(key.begin() + static_cast<std::ptrdiff_t>(at) + 4, key.end(), ::isdigit))
        {
            const std::string field_key(key.substr(0, at));
            for (const Plain& p : PLAIN)
            {
                if (field_key == p.key && p.size == 1)
                {
                    return std::make_unique<FieldSpec>(FieldSpec{p.key, p.field, 1, std::stoi(std::string(key.substr(at + 4))), {}});
                }
            }
            return nullptr;
        }
        for (const BitGroup& g : BIT_GROUPS)
        {
            const std::string_view prefix = g.key_prefix;
            if (key.substr(0, prefix.size()) != prefix)
            {
                continue;
            }
            const auto bit = Sym(std::string(g.symbol_prefix) + Upper(key.substr(prefix.size())));
            if (bit && *bit >= 0 && *bit < 8)
            {
                return std::make_unique<FieldSpec>(FieldSpec{{}, g.field, 1, static_cast<int>(*bit), {}});
            }
        }
        return nullptr;
    }

    // The value of a word the files write for a number: a room (Room097), a facing (NE...), a Friday
    // state (FLY_DOWN), or a symbol of the disassembly's
    std::optional<uint32_t> Word(const Value& v)
    {
        if (v.IsInt())
        {
            return static_cast<uint32_t>(v.number);
        }
        if (v.type == Value::Type::BOOL)
        {
            return v.number ? 0xFFu : 0u;
        }
        if (!v.IsStr())
        {
            return std::nullopt;
        }
        const std::string& t = v.text;
        if (t.size() > 4 && t.compare(0, 4, "Room") == 0 && std::all_of(t.begin() + 4, t.end(), ::isdigit))
        {
            return static_cast<uint32_t>(std::stoi(t.substr(4)));
        }
        static const char* const FACINGS[4] = {"NE", "SE", "SW", "NW"};
        for (uint32_t k = 0; k < 4; ++k)
        {
            if (t == FACINGS[k])
            {
                return k << 6;
            }
        }
        if (const auto f = Sym("FRIDAY_" + t))
        {
            return static_cast<uint32_t>(*f);
        }
        return std::nullopt;
    }

    bool IsEventStep(const std::string& op)
    {
        static const char* const NOT_EVENTS[] = {"dialogue", "wait", "wait_until", "repeat", "if", "let", "call", "goto", "label",
                                                 "abandon", "set", "add", "set_flag", "clear_flag", "friday", "return", "for_each_entity"};
        return std::none_of(std::begin(NOT_EVENTS), std::end(NOT_EVENTS), [&](const char* n) { return op == n; });
    }
} // namespace

const FieldSpec* FindField(std::string_view key)
{
    FieldTable& table = Fields();
    std::lock_guard<std::mutex> guard(table.lock);
    const auto it = table.found.find(key);
    if (it != table.found.end())
    {
        return it->second.get();
    }
    std::unique_ptr<FieldSpec> spec = MakeField(key);
    FieldSpec* out = spec.get();
    if (spec)
    {
        // The key lives in the table's own string
        auto [where, inserted] = table.found.emplace(std::string(key), std::move(spec));
        (void)inserted;
        where->second->key = where->first;
    }
    return out;
}

namespace
{
    // The size Resolve gives an operand (an immediate's by its digits, a {local}'s 4, a from:'s the
    // value's it reads, a [cell] pair's 2; 0 for a decimal, a symbol or a word), found without running
    // it: the capability check's, and AssignEntity's own (WriteSize), so the two can't differ
    int RefSize(const Value& ref)
    {
        if (ref.IsStr())
        {
            for (const TopVar& t : TOP_VARS)
            {
                if (ref.text == t.key)
                {
                    return t.size;
                }
            }
            return 4;
        }
        if (const Value* fn = ref.Find("flag_number"))
        {
            const Value* bits = fn->Find("bits");
            return bits && bits->IsInt() ? static_cast<int>(bits->number / 8) : 1;
        }
        if (ref.Find("ram"))
        {
            return 1;
        }
        if (ref.IsMap() && !ref.fields.empty())
        {
            const Value* field = ref.fields[0].first == "entity" ? ref.Find("field") : &ref.fields[0].second;
            const FieldSpec* spec = field && field->IsStr() ? FindField(field->text) : nullptr;
            return spec ? spec->size : 0;
        }
        return 4;
    }
    int ValueSize(const Value& v)
    {
        if (v.IsInt())
        {
            return DigitsSize(v);
        }
        if (v.IsMap())
        {
            if (v.Find("local") && v.fields.size() == 1)
            {
                return 4;
            }
            if (const Value* from = v.Find("from"))
            {
                return RefSize(*from);
            }
            if (const Value* minus = v.Find("minus"))
            {
                return ValueSize(*minus);
            }
        }
        if (v.IsList() && v.items.size() == 2 && v.items[0].IsInt() && v.items[1].IsInt())
        {
            return 2;
        }
        return 0;
    }
} // namespace

// The bytes a set/add writes to a field from its offset (AssignEntity's): a bit's 1, an add's the
// field's, an and/or/xor's or a value's its immediate's (a word written to a byte field covers the
// next field too: anim_ctrl: 0x8141 is AnimCtrl and SpriteGraphic), else the field's
int WriteSize(const FieldSpec& spec, const Value& v, bool add)
{
    if (spec.bit >= 0)
    {
        return 1;
    }
    if (add)
    {
        return spec.size;
    }
    if (v.IsMap() && (v.Find("and") || v.Find("or") || v.Find("xor")))
    {
        const int size = ValueSize(v.fields[0].second);
        return size == 0 || size == 4 ? spec.size : size;
    }
    // (a {local}'s 4 is the field's too: a local is written at the field's size)
    const int size = ValueSize(v);
    return size == 0 || (size == 4 && !v.IsInt()) ? spec.size : size;
}

namespace
{
    bool IsTarget(const std::string& key)
    {
        return key == "self" || key == "player" || key == "entity" || key == "each" || key == "talker";
    }
    bool IsTopVar(const std::string& key)
    {
        return std::any_of(std::begin(TOP_VARS), std::end(TOP_VARS), [&](const TopVar& t) { return key == t.key; });
    }
    // assign: a set/add's (AssignEntity's own keys too: facing, ground_height from the heightmap)
    std::string FieldsProblem(const Value& fields, bool assign = false)
    {
        if (!fields.IsMap())
        {
            return {};
        }
        for (const auto& [key, v] : fields.fields)
        {
            if (assign && (key == "facing" || (key == "ground_height" && v.IsStr())))
            {
                continue;
            }
            if (key != "slot" && !FindField(key))
            {
                return "no field " + key;
            }
        }
        return {};
    }
    std::string RamProblem(const Value& v)
    {
        for (const auto& [name, x] : v.fields)
        {
            (void)x;
            if (!Sym(VarName(name)))
            {
                return "no RAM value " + name + " (" + VarName(name) + ")";
            }
        }
        return v.IsMap() ? std::string() : std::string("ram takes a map");
    }
    std::string TestProblem(const Value& t)
    {
        if (t.IsStr())
        {
            return t.text == "placed" ? std::string() : "no test " + t.text;
        }
        if (t.IsList())
        {
            for (const Value& item : t.items)
            {
                if (std::string why = TestProblem(item); !why.empty())
                {
                    return why;
                }
            }
            return {};
        }
        if (!t.IsMap())
        {
            return "no test " + Cs::FlowText(t);
        }
        if (t.Find("local"))
        {
            return {};
        }
        for (const auto& [key, v] : t.fields)
        {
            std::string why;
            if (key == "yes_no" || key == "flag_number")
            {
            }
            else if (key == "flags")
            {
                for (const auto& [which, list] : v.fields)
                {
                    (void)list;
                    if (which != "set" && which != "clear")
                    {
                        why = "no flags test " + which;
                    }
                }
            }
            else if (key == "not" || key == "all")
            {
                why = TestProblem(v);
            }
            else if (key == "any")
            {
                for (const Value& item : v.items)
                {
                    why = why.empty() ? TestProblem(item) : why;
                }
            }
            else if (key == "friday")
            {
                for (const auto& [which, want] : v.fields)
                {
                    (void)want;
                    if (which != "current" && which != "next")
                    {
                        why = "no friday test " + which;
                    }
                }
            }
            else if (IsTarget(key))
            {
                why = FieldsProblem(v);
            }
            else if (key == "ram")
            {
                why = RamProblem(v);
            }
            else if (!IsTopVar(key))
            {
                why = "no test " + key;
            }
            if (!why.empty())
            {
                return why;
            }
        }
        return {};
    }
    std::string AssignProblem(const Value& target)
    {
        if (!target.IsMap())
        {
            return "set/add takes a map";
        }
        for (const auto& [key, v] : target.fields)
        {
            std::string why;
            if (IsTarget(key))
            {
                why = FieldsProblem(v, true);
            }
            else if (key == "ram")
            {
                why = RamProblem(v);
            }
            else if (key != "flag_number" && key != "playback" && !IsTopVar(key))
            {
                why = "no value " + key;
            }
            if (!why.empty())
            {
                return why;
            }
        }
        return {};
    }
} // namespace

std::string CheckVocabulary(const Value& body, std::optional<int> dialogues)
{
    std::string out;
    Cs::ForEachStep(body, "Do", [&](const Value& s, const std::string& path) {
        if (!out.empty() || !s.IsMap() || s.fields.empty())
        {
            return;
        }
        const std::string op = s.Op();
        const Value& v = s.fields[0].second;
        std::string why;
        if (op == "set" || op == "add")
        {
            why = AssignProblem(v);
        }
        else if (op == "if" || op == "wait_until")
        {
            why = TestProblem(v);
        }
        else if (op == "repeat")
        {
            if (const Value* until = v.Find("until"))
            {
                why = TestProblem(*until);
            }
        }
        else if (op == "dialogue")
        {
            const Value* id = &v;
            if (v.IsMap())
            {
                for (const auto& [key, x] : v.fields)
                {
                    (void)x;
                    if (key != "id" && key != "hold" && key != "local")
                    {
                        why = "no dialogue key " + key;
                    }
                }
                id = v.Find("id");
                if (const Value* hold = v.Find("hold"); why.empty() && hold && hold->IsInt() && hold->number < 1)
                {
                    why = "dialogue hold " + Cs::FlowText(*hold) + " isn't Sleep's d1 + 1 (at least 1)";
                }
            }
            if (why.empty() && dialogues && id && id->IsInt() && (id->number < 0 || id->number >= *dialogues))
            {
                why = "dialogue " + Cs::FlowText(*id) + " isn't one of the " + std::to_string(*dialogues) +
                      " cutscene dialogues (dialogue/cutscene_dialogue.yaml)";
            }
        }
        else if (op == "fade")
        {
            for (const auto& [which, colour] : v.fields)
            {
                (void)which;
                if (!colour.IsStr() || (colour.text != "dark" && colour.text != "white" && colour.text != "black"))
                {
                    why = "no fade colour " + Cs::FlowText(colour);
                }
            }
        }
        if (!why.empty())
        {
            out = path + ": " + why;
        }
    });
    return out;
}

std::string CheckVocabulary(const Cs::CutsceneSet& set, std::optional<int> dialogues)
{
    for (const Cs::Cutscene& c : set.cutscenes)
    {
        if (!c.lua.empty() || c.raw)
        {
            continue;
        }
        if (std::string why = CheckVocabulary(c.body, dialogues); !why.empty())
        {
            return Cs::FileName(static_cast<int>(c.index)) + ": " + why;
        }
    }
    for (const Cs::Helper& h : set.helpers)
    {
        if (h.raw)
        {
            continue;
        }
        if (std::string why = CheckVocabulary(h.body, dialogues); !why.empty())
        {
            return "cutscenes/helpers.yaml: " + h.name + ": " + why;
        }
    }
    return {};
}

Runner::Runner(const Cs::CutsceneSet& set_in, World& world_in, CutsceneDialogue& dialogue_in, LogFunction log_in)
    : set(set_in), world(world_in), dialogue(dialogue_in), log(std::move(log_in))
{
}

Runner::~Runner()
{
    CloseLua();
}

bool Runner::IsLua(int cutscene) const
{
    return cutscene >= 0 && cutscene < static_cast<int>(set.cutscenes.size()) && !set.cutscenes[static_cast<std::size_t>(cutscene)].raw &&
           !set.cutscenes[static_cast<std::size_t>(cutscene)].lua.empty();
}

bool Runner::EnterLua(int cutscene)
{
    std::string why;
    const int body = lua ? lua->Open(cutscene, why) : 0;
    if (body == 0)
    {
        lua_fault = true;
        Fail(Cs::CutsceneName(cutscene) + "'s Lua: " + (lua ? why : std::string("no Lua host")));
        return false;
    }
    Frame f;
    f.kind = Frame::Kind::LUA;
    f.body = body;
    f.name = Cs::CutsceneName(cutscene);
    stack.push_back(f);
    return true;
}

void Runner::CloseLua()
{
    for (const Frame& f : stack)
    {
        if (f.kind == Frame::Kind::LUA && lua)
        {
            lua->Close(f.body);
        }
    }
    std::erase_if(stack, [](const Frame& f) { return f.kind == Frame::Kind::LUA; });
}

std::optional<Runner::Status> Runner::StepLua()
{
    // The body's next segment: what it asked for done as the steps' would be (nullopt: go on with
    // the stack)
    using Kind = LuaBodies::Segment::Kind;
    const int body = stack.back().body;
    const LuaBodies::Segment segment = lua->Resume(body, std::exchange(lua_answer, std::nullopt));
    switch (segment.kind)
    {
    case Kind::FAULT:
        lua_fault = true;
        Fail("Lua: " + segment.text);
        return Status::FAULT;
    case Kind::END:
        lua->Close(body);
        stack.pop_back();
        if (segment.flag)
        {
            // cutscene.abandon(): the cutscene ends here, as the steps' abandon
            abandoned = true;
            CloseLua();
            stack.clear();
        }
        return std::nullopt;
    case Kind::WAIT:
    {
        lua_frames += static_cast<uint64_t>(segment.value);
        if (const std::optional<uint64_t> cap = lua->FrameCap(); cap && lua_frames > *cap)
        {
            lua_fault = true;
            Fail("Lua: waited past limits.cutscene_frames (" + std::to_string(*cap) + " frames)");
            return Status::FAULT;
        }
        pending = static_cast<int>(segment.value);
        break;
    }
    case Kind::DIALOGUE:
    case Kind::SAY:
        request = DialogueRequest{};
        request.cutscene = static_cast<uint16_t>(index);
        request.id = static_cast<uint16_t>(segment.value);
        if (segment.kind == Kind::SAY)
        {
            // (API 15) {keep = true}: the box left up for the next say or dialogue
            request.text = segment.text;
            request.keep = segment.flag;
        }
        phase = Phase::FLUSHED;
        pending = 1;
        break;
    case Kind::FADE:
        if (!Event("fade", Value::Map({{segment.flag ? "in" : "out", Value::Str(segment.text)}})))
        {
            return Status::FAULT;
        }
        break;
    case Kind::LOAD_ROOM:
    {
        for (const auto& [field, value] : segment.fields)
        {
            if (field == "room")
            {
                world.WriteVar("g_CurrentRoom", 2, static_cast<uint32_t>(value));
            }
            else if (field == "original_room")
            {
                world.WriteVar("g_OriginalRoom", 2, static_cast<uint32_t>(value));
            }
            else if (field == "x" || field == "y")
            {
                world.WriteField(Entity{Entity::Kind::PLAYER, 0}, field == "x" ? "X" : "Y", 1, static_cast<uint32_t>(value));
            }
        }
        // The caller's room is gone: the cutscene ends there, abandoned (the steps' load_room
        // then abandon)
        CloseLua();
        stack.clear();
        abandoned = true;
        if (!Event("load_room", Value::Map({{"display", Value::Str(segment.text)}, {"lookup_warp", Value::Dec(0)}})))
        {
            return Status::FAULT;
        }
        break;
    }
    case Kind::RUN:
    {
        const int target = static_cast<int>(segment.value);
        if (IsLua(target))
        {
            if (!EnterLua(target))
            {
                return Status::FAULT;
            }
            return std::nullopt;
        }
        const std::string needs = Missing(target);
        if (!needs.empty())
        {
            Fail("cutscene.run(" + std::to_string(target) + ") needs " + needs + ", which the engine doesn't run yet");
            return Status::FAULT;
        }
        std::string name;
        const Value* run = BodyOf(Cs::CutsceneName(target), &name);
        if (!run || !EnterAt(run, name, "", Frame::Kind::CALL))
        {
            if (running)
            {
                Fail("cutscene.run(" + std::to_string(target) + "): no body");
            }
            return Status::FAULT;
        }
        return std::nullopt;
    }
    }
    if (!running)
    {
        return error.empty() ? Status::DONE : Status::FAULT;
    }
    if (pending > 0)
    {
        --pending;
        return Status::FRAME;
    }
    return std::nullopt;
}

const Value* Runner::BodyOf(const std::string& target, std::string* name) const
{
    if (const auto i = Cs::CutsceneIndex(target))
    {
        if (*i >= 0 && *i < static_cast<int>(set.cutscenes.size()))
        {
            const Cs::Cutscene& c = set.cutscenes[static_cast<std::size_t>(*i)];
            if (name)
            {
                *name = target;
            }
            return c.raw || !c.lua.empty() ? nullptr : &c.body;
        }
        return nullptr;
    }
    if (const Cs::Helper* h = set.FindHelper(target))
    {
        if (name)
        {
            *name = target;
        }
        return h->raw ? nullptr : &h->body;
    }
    return nullptr;
}

void Runner::Need(const Value& body, std::vector<std::string>& seen, std::string& out) const
{
    Cs::ForEachStep(body, "", [&](const Value& s, const std::string&)
    {
        if (!out.empty())
        {
            return;
        }
        const std::string op = s.Op();
        std::string target;
        if ((op == "call" || op == "goto") && s.IsMap())
        {
            const Value& t = s.fields[0].second;
            if (t.IsStr())
            {
                target = t.text;
            }
            else if (const Value* h = t.Find("helper"))
            {
                target = h->text;
            }
            else if (const Value* c = t.Find("cutscene"))
            {
                target = c->text;
            }
            if (std::find(seen.begin(), seen.end(), target) == seen.end())
            {
                seen.push_back(target);
                const Value* b = BodyOf(target, nullptr);
                if (!b && lua)
                {
                    if (const auto i = Cs::CutsceneIndex(target); i && IsLua(*i))
                    {
                        return; // (a Lua: body: what it runs is checked as it runs it)
                    }
                }
                if (!b)
                {
                    out = target + " (Raw or Lua)";
                    return;
                }
                Need(*b, seen, out);
            }
            return;
        }
        if (op == "dialogue")
        {
            // The cutscene dialogue's own capability check (the seam's): an id's entry, or for a
            // computed one ({local}) every entry
            const Value* id = s.IsMap() ? &s.fields[0].second : nullptr;
            if (id && id->IsMap() && id->Find("id"))
            {
                id = id->Find("id");
            }
            std::optional<uint16_t> fixed;
            if (id && id->IsInt())
            {
                fixed = static_cast<uint16_t>(id->number);
            }
            const std::string why = dialogue.Missing(fixed);
            if (!why.empty())
            {
                char name[32];
                std::snprintf(name, sizeof name, "$%03X", fixed ? static_cast<unsigned>(*fixed) : 0u);
                out = "cutscene dialogue " + (fixed ? std::string(name) : std::string("{local}")) + " (" + why + ")";
            }
            return;
        }
        // The RAM values it names (`ram:`): the world must keep each
        std::function<void(const Value&)> rams = [&](const Value& v) {
            for (const auto& [key, x] : v.fields)
            {
                if (key == "ram")
                {
                    std::vector<std::string> names;
                    if (x.IsStr())
                    {
                        names.push_back(x.text);
                    }
                    for (const auto& field : x.fields)
                    {
                        names.push_back(field.first);
                    }
                    for (const std::string& name : names)
                    {
                        if (out.empty() && !world.SupportsVar(VarName(name)))
                        {
                            out = "the RAM value " + name + " (" + VarName(name) + ")";
                        }
                    }
                }
                else if (key != "do" && key != "then" && key != "else")
                {
                    rams(x);
                }
            }
            for (const Value& item : v.items)
            {
                rams(item);
            }
        };
        rams(s);
        if (!out.empty())
        {
            return;
        }
        // The player's fields it reads (`from: {player: key}`, a test's `player: {key: ...}`): the
        // world must have each
        const auto read = [&](const std::string& key) {
            const FieldSpec* spec = key == "slot" ? nullptr : FindField(key);
            if (out.empty() && spec && spec->var.empty() && !world.SupportsPlayerRead(spec->field))
            {
                out = "the player's " + key + " (" + std::string(spec->field) + ")";
            }
        };
        const bool tests = op == "if" || op == "wait_until" || op == "repeat";
        std::function<void(const Value&)> reads = [&](const Value& v) {
            for (const auto& [key, x] : v.fields)
            {
                if (key == "do" || key == "then" || key == "else")
                {
                    continue;
                }
                if (const Value* field = key == "from" ? x.Find("player") : nullptr; field && field->IsStr())
                {
                    read(field->text);
                }
                if (tests && key == "player" && x.IsMap())
                {
                    for (const auto& field : x.fields)
                    {
                        read(field.first);
                    }
                }
                reads(x);
            }
            for (const Value& item : v.items)
            {
                reads(item);
            }
        };
        reads(s);
        if (!out.empty())
        {
            return;
        }
        if ((op == "set" || op == "add") && s.IsMap())
        {
            // The entity fields it writes: the world must keep each
            for (const auto& [target, fields] : s.fields[0].second.fields)
            {
                if ((target != "player" && target != "self" && target != "entity" && target != "each" && target != "talker") ||
                    !fields.IsMap())
                {
                    continue;
                }
                // (the player's own: a world may keep a field of the entities' it doesn't keep of the player's)
                const auto supports = [&](std::string_view field)
                { return target == "player" ? world.SupportsPlayerField(field) : world.SupportsField(field); };
                for (const auto& [key, value] : fields.fields)
                {
                    const FieldSpec* spec = key == "slot" ? nullptr : FindField(key);
                    if (!spec || !spec->var.empty())
                    {
                        continue;
                    }
                    if (!supports(spec->field))
                    {
                        out = "the " + target + "'s " + key + " (" + std::string(spec->field) + ")";
                        return;
                    }
                    // Every byte the write covers: each field that starts within it the world keeps
                    // too, so none of them is dropped (anim_ctrl: 0x8141's SpriteGraphic)
                    const auto at = Sym(std::string(spec->field));
                    const int size = WriteSize(*spec, value, op == "add");
                    for (int k = 1; at && k < size; ++k)
                    {
                        const auto next = Cs::EntityFieldAt(*at + k);
                        if (next && !supports(*next))
                        {
                            out = "the " + target + "'s " + key + " (" + *next + ")";
                            return;
                        }
                    }
                }
            }
        }
        std::string event;
        if (op == "let" && s.IsMap())
        {
            for (const auto& [reg, v] : s.fields[0].second.fields)
            {
                if (v.IsMap() && v.Find("random"))
                {
                    event = "random";
                }
            }
        }
        else if (op == "set" && s.IsMap())
        {
            const Value& v = s.fields[0].second;
            if (v.Find("playback"))
            {
                event = "playback_word";
            }
            else if (const Value* r = v.Find("room"); r && r->IsMap())
            {
                event = "room_transition";
            }
            else if (const Value* p = v.Find("player"); p && p->IsMap())
            {
                if (const Value* g = p->Find("ground_height"); g && g->IsStr())
                {
                    event = "ground_from_heightmap";
                }
            }
        }
        else if (op == "wait_until" && s.IsMap() && s.fields[0].second.Find("friday"))
        {
            event = "friday_wait";
        }
        else if (op == "for_each_entity" || op == "if")
        {
            // `respawn` inside is a step of its own; `if: placed` reads it
        }
        else if (IsEventStep(op))
        {
            event = op;
        }
        if (!event.empty() && !world.Supports(event))
        {
            out = event;
        }
        else if (!event.empty() && s.IsMap())
        {
            // A form of the step the world doesn't run (load_room's start_game...)
            const std::string form = world.Unsupported(event, s.fields[0].second);
            if (!form.empty())
            {
                out = event + " (" + form + ")";
            }
        }
    });
}

std::string Runner::Missing(int cutscene) const
{
    if (cutscene < 0 || cutscene >= static_cast<int>(set.cutscenes.size()))
    {
        return "the cutscene";
    }
    const Cs::Cutscene& c = set.cutscenes[static_cast<std::size_t>(cutscene)];
    if (c.raw)
    {
        return "its code (Raw: " + c.raw->reason + ")";
    }
    if (!c.lua.empty())
    {
        return lua ? std::string() : "Lua cutscenes (no Lua host)";
    }
    std::vector<std::string> seen{Cs::CutsceneName(cutscene)};
    std::string out;
    Need(c.body, seen, out);
    return out;
}

Runner::Status Runner::Start(int cutscene)
{
    index = cutscene;
    running = false;
    abandoned = false;
    error.clear();
    CloseLua();
    stack.clear();
    lua_fault = false;
    lua_frames = 0;
    lua_answer.reset();
    pending = 0;
    phase = Phase::NONE;
    polling = nullptr;
    world_wait = false;
    placed = false;
    d.fill(0);
    saved.fill(0);
    missing = Missing(cutscene);
    if (!missing.empty())
    {
        if (log)
        {
            log("Cutscene " + Cs::CutsceneName(cutscene) + " needs " + missing + ", which the engine doesn't run yet: not run");
        }
        return Status::UNSUPPORTED;
    }
    // ProcessDialogueScriptAction's d0: its lsl.w #2 leaves the id times 4 in the low word (the high
    // word is what the caller left: 0 here). Check makes sure a step reads d0 only after a let of
    // it, but a let of a byte or a word keeps the rest.
    d[0] = (static_cast<uint32_t>(cutscene) << 2) & 0xFFFF;
    if (IsLua(cutscene))
    {
        running = true;
        if (!EnterLua(cutscene))
        {
            return Status::FAULT;
        }
        return Status::FRAME;
    }
    Frame f;
    f.kind = Frame::Kind::BODY;
    f.list = &set.cutscenes[static_cast<std::size_t>(cutscene)].body;
    f.name = Cs::CutsceneName(cutscene);
    stack.push_back(f);
    running = true;
    return Status::FRAME;
}

void Runner::Fail(const std::string& message)
{
    error = Where() + ": " + message;
    running = false;
    CloseLua();
    if (log)
    {
        log("Cutscene " + Cs::CutsceneName(index) + " stopped at " + error);
    }
}

std::string Runner::Where() const
{
    std::string out;
    for (const Frame& f : stack)
    {
        if (!f.name.empty())
        {
            out = f.name;
        }
    }
    if (!stack.empty() && stack.back().kind == Frame::Kind::LUA)
    {
        out += " (Lua)";
    }
    else if (!stack.empty() && stack.back().pc > 0 && stack.back().pc <= stack.back().list->items.size())
    {
        out += " " + Cs::FlowText(stack.back().list->items[stack.back().pc - 1]);
    }
    return out;
}

uint32_t Runner::Register(const std::string& name) const
{
    if (name.size() == 2 && name[0] == 'd' && name[1] >= '0' && name[1] <= '7')
    {
        return d[static_cast<std::size_t>(name[1] - '0')];
    }
    if (name.size() == 8 && name.compare(0, 7, "saved_d") == 0 && name[7] >= '0' && name[7] <= '7')
    {
        return saved[static_cast<std::size_t>(name[7] - '0')];
    }
    return 0;
}

Runner::Status Runner::Step(const Joypad& pad)
{
    if (!running)
    {
        return error.empty() ? Status::DONE : Status::FAULT;
    }
    if (pending > 0)
    {
        --pending;
        return Status::FRAME;
    }
    if (world_wait)
    {
        if (world.Waiting())
        {
            // (A helper the world ran inside it, RunNow, may have faulted)
            return running ? Status::FRAME : Status::FAULT;
        }
        world_wait = false;
    }
    if (phase == Phase::FLUSHED)
    {
        dialogue.Begin(request);
        phase = Phase::BOX;
    }
    if (phase == Phase::BOX)
    {
        if (!dialogue.Tick(pad))
        {
            return Status::FRAME;
        }
        // Over, with no frame taken: the cutscene goes on in this Step
        phase = Phase::NONE;
        const DialogueResult result = dialogue.Result();
        if (!result.error.empty())
        {
            Fail(result.error);
            return Status::FAULT;
        }
        if (result.yes_no)
        {
            world.WriteVar("g_YesNoPromptResult", 1, *result.yes_no);
        }
        if (!stack.empty() && stack.back().kind == Frame::Kind::LUA && !request.text)
        {
            // cutscene.dialogue's value: the latch as the entry left it (a say answers nothing)
            lua_answer = world.ReadVar("g_YesNoPromptResult", 1) != 0;
        }
        if (request.hold)
        {
            // ShowCutsceneDialogueAndWait's Sleep(d1): d1 + 1 frames, the first this one
            if (*request.hold < 1)
            {
                Fail("dialogue hold 0 isn't Sleep's d1 + 1 (at least 1)");
                return Status::FAULT;
            }
            pending = static_cast<int>(*request.hold) - 1;
            return Status::FRAME;
        }
    }
    if (polling)
    {
        if (!Test(*polling))
        {
            return running ? Status::FRAME : Status::FAULT;
        }
        polling = nullptr;
    }
    while (running)
    {
        if (stack.empty())
        {
            running = false;
            if (log)
            {
                log("Cutscene " + Cs::CutsceneName(index) + (abandoned ? " ended (abandoned)" : " ended"));
            }
            return Status::DONE;
        }
        Frame& f = stack.back();
        if (f.kind == Frame::Kind::LUA)
        {
            if (const std::optional<Status> lua_status = StepLua())
            {
                return *lua_status;
            }
            continue;
        }
        if (f.pc >= f.list->items.size())
        {
            if (Again(f))
            {
                continue;
            }
            if (running)
            {
                stack.pop_back();
            }
            continue;
        }
        const Value& s = f.list->items[f.pc++];
        if (!Run(s))
        {
            if (!running)
            {
                return Status::FAULT;
            }
            if (pending > 0)
            {
                --pending;
                return Status::FRAME;
            }
        }
    }
    return error.empty() ? Status::DONE : Status::FAULT;
}

bool Runner::Again(Frame& f)
{
    switch (f.kind)
    {
    case Frame::Kind::REPEAT:
        if (f.remaining > 0)
        {
            --f.remaining;
            f.pc = 0;
            return true;
        }
        return false;
    case Frame::Kind::UNTIL:
        if (!Test(*f.until))
        {
            if (!running)
            {
                return false;
            }
            stack.back().pc = 0;
            return true;
        }
        return false;
    case Frame::Kind::EACH:
        ++f.slot;
        if (f.slot < f.end && (world.ReadField(Entity{Entity::Kind::SLOT, f.slot}, "X", 1) & 0x80) == 0)
        {
            f.pc = 0;
            return true;
        }
        return false;
    default:
        return false;
    }
}

bool Runner::RunNow(const std::string& helper)
{
    if (!running)
    {
        return false;
    }
    std::string name;
    const Value* body = Cs::CutsceneIndex(helper) ? nullptr : BodyOf(helper, &name);
    if (!body)
    {
        Fail("no helper " + helper + " to run (raw, or not in the set)");
        return false;
    }
    // The cutscene's own waits, kept: the helper's steps run inside the step that called
    const int pending_was = pending;
    const bool world_wait_was = world_wait;
    const Value* polling_was = polling;
    const Phase phase_was = phase;
    pending = 0;
    world_wait = false;
    polling = nullptr;
    const std::size_t base = stack.size();
    EnterAt(body, name, "", Frame::Kind::CALL);
    while (running && stack.size() > base)
    {
        Frame& f = stack.back();
        if (f.kind == Frame::Kind::LUA)
        {
            Fail(helper + " calls a Lua body, which can't run inside a step");
            break;
        }
        if (f.pc >= f.list->items.size())
        {
            if (!Again(f) && running)
            {
                stack.pop_back();
            }
            continue;
        }
        const Value& s = f.list->items[f.pc++];
        const bool ran = Run(s);
        if (running && (!ran || pending > 0 || world_wait || polling || phase != phase_was))
        {
            Fail(helper + "'s " + Cs::FlowText(s) + " waits, which a step inside one frame can't");
        }
    }
    if (!running)
    {
        return false;
    }
    pending = pending_was;
    world_wait = world_wait_was;
    polling = polling_was;
    phase = phase_was;
    return true;
}

bool Runner::FindLabel(const Value& list, const std::string& label, std::vector<std::pair<const Value*, std::size_t>>& path) const
{
    for (std::size_t k = 0; k < list.items.size(); ++k)
    {
        const Value& s = list.items[k];
        if (s.Op() == "label" && s.IsMap() && s.fields[0].second.IsStr() && s.fields[0].second.text == label)
        {
            path.push_back({&list, k + 1});
            return true;
        }
        if (s.Op() == "if")
        {
            for (const char* branch : {"then", "else"})
            {
                if (const Value* b = s.Find(branch))
                {
                    path.push_back({&list, k + 1});
                    if (FindLabel(*b, label, path))
                    {
                        return true;
                    }
                    path.pop_back();
                }
            }
        }
    }
    return false;
}

bool Runner::EnterAt(const Value* body, const std::string& name, const std::string& label, Frame::Kind kind)
{
    if (label.empty())
    {
        Frame f;
        f.kind = kind;
        f.list = body;
        f.name = name;
        stack.push_back(f);
        return true;
    }
    std::vector<std::pair<const Value*, std::size_t>> path;
    if (!FindLabel(*body, label, path))
    {
        Fail(name + " has no label " + label);
        return false;
    }
    for (std::size_t k = 0; k < path.size(); ++k)
    {
        Frame f;
        f.kind = k == 0 ? kind : Frame::Kind::BRANCH;
        f.list = path[k].first;
        f.pc = path[k].second;
        if (k == 0)
        {
            f.name = name;
        }
        stack.push_back(f);
    }
    return true;
}

bool Runner::Flag(int flag)
{
    return (world.ReadFlagByte(flag >> 3) >> (flag & 7)) & 1;
}

void Runner::SetFlag(int flag, bool on)
{
    const uint8_t old = world.ReadFlagByte(flag >> 3);
    const uint8_t bit = static_cast<uint8_t>(1u << (flag & 7));
    world.WriteFlagByte(flag >> 3, static_cast<uint8_t>(on ? (old | bit) : (old & ~bit)));
}

Value Runner::Locals(const Value& v)
{
    if (v.IsMap() && v.fields.size() == 1 && v.fields[0].first == "local" && v.fields[0].second.IsStr())
    {
        return Value::Int(Register(v.fields[0].second.text), 8);
    }
    Value out = v;
    for (auto& item : out.items)
    {
        item = Locals(item);
    }
    for (auto& field : out.fields)
    {
        field.second = Locals(field.second);
    }
    if (out.IsStr() && out.text == "each")
    {
        for (auto it = stack.rbegin(); it != stack.rend(); ++it)
        {
            if (it->kind == Frame::Kind::EACH)
            {
                return Value::Map({{"slot", Value::Dec(it->slot)}});
            }
        }
    }
    return out;
}

std::optional<Entity> Runner::EntityOf(const std::string& key, const Value& v, const Value** fields)
{
    *fields = &v;
    if (key == "self")
    {
        return Entity{Entity::Kind::SELF, 0};
    }
    if (key == "player")
    {
        return Entity{Entity::Kind::PLAYER, 0};
    }
    if (key == "talker")
    {
        return Entity{Entity::Kind::TALKER, 0};
    }
    if (key == "each")
    {
        for (auto it = stack.rbegin(); it != stack.rend(); ++it)
        {
            if (it->kind == Frame::Kind::EACH)
            {
                return Entity{Entity::Kind::SLOT, it->slot};
            }
        }
        Fail("each outside for_each_entity");
        return std::nullopt;
    }
    if (key == "entity")
    {
        const Value* slot = v.IsMap() ? v.Find("slot") : nullptr;
        if (v.IsInt())
        {
            return Entity{Entity::Kind::SLOT, static_cast<int>(v.number)};
        }
        if (slot && slot->IsInt())
        {
            return Entity{Entity::Kind::SLOT, static_cast<int>(slot->number)};
        }
        Fail("an entity with no slot");
    }
    return std::nullopt;
}

// A {from: ...} reference's value, and its size
uint32_t Runner::ReadRef(const Value& ref, int* size)
{
    int s = 4;
    uint32_t value = 0;
    if (ref.IsStr())
    {
        bool found = false;
        for (const TopVar& t : TOP_VARS)
        {
            if (ref.text == t.key)
            {
                s = t.size;
                value = world.ReadVar(t.var, s);
                found = true;
            }
        }
        if (!found)
        {
            Fail("no value " + ref.text);
        }
    }
    else if (const Value* fn = ref.Find("flag_number"))
    {
        const Value* low = fn->Find("low");
        const Value* bits = fn->Find("bits");
        s = bits && bits->IsInt() ? static_cast<int>(bits->number / 8) : 1;
        const int byte = low && low->IsInt() ? static_cast<int>(low->number / 8) : 0;
        for (int k = 0; k < s; ++k)
        {
            value = (value << 8) | world.ReadFlagByte(byte + k);
        }
    }
    else if (const Value* ram = ref.Find("ram"))
    {
        s = 1;
        value = world.ReadVar(VarName(ram->text), 1);
    }
    else if (ref.IsMap() && !ref.fields.empty())
    {
        const std::string& who = ref.fields[0].first;
        std::string key;
        const Value* unused = nullptr;
        std::optional<Entity> e;
        if (who == "entity")
        {
            e = EntityOf(who, ref.fields[0].second, &unused);
            const Value* field = ref.Find("field");
            key = field && field->IsStr() ? field->text : "";
        }
        else
        {
            e = EntityOf(who, ref.fields[0].second, &unused);
            key = ref.fields[0].second.IsStr() ? ref.fields[0].second.text : "";
        }
        const FieldSpec* spec = FindField(key);
        if (!e || !spec)
        {
            if (running)
            {
                Fail("no field " + Cs::FlowText(ref));
            }
            return 0;
        }
        s = spec->size;
        if (!spec->var.empty())
        {
            value = world.ReadVar(spec->var, s);
        }
        else
        {
            value = world.ReadField(*e, spec->field, s);
            if (spec->bit >= 0)
            {
                value = (value >> spec->bit) & 1;
            }
        }
    }
    else
    {
        Fail("no value " + Cs::FlowText(ref));
    }
    if (size)
    {
        *size = s;
    }
    return value;
}

// An operand's value; size: the immediate's (0 a decimal), the register's (4) or the field's
uint32_t Runner::Resolve(const Value& v, int* size)
{
    if (size)
    {
        *size = 0;
    }
    if (v.IsInt())
    {
        if (size)
        {
            *size = DigitsSize(v);
        }
        return static_cast<uint32_t>(v.number);
    }
    if (v.IsMap())
    {
        if (const Value* l = v.Find("local"); l && v.fields.size() == 1)
        {
            if (size)
            {
                *size = 4;
            }
            return Register(l->text);
        }
        if (const Value* from = v.Find("from"))
        {
            return ReadRef(*from, size);
        }
        if (const Value* minus = v.Find("minus"))
        {
            return 0u - Resolve(*minus, size);
        }
    }
    if (v.IsList() && v.items.size() == 2 && v.items[0].IsInt() && v.items[1].IsInt())
    {
        if (size)
        {
            *size = 2;
        }
        return static_cast<uint32_t>(((v.items[0].number & 0xFF) << 8) | (v.items[1].number & 0xFF));
    }
    if (const auto w = Word(v))
    {
        return *w;
    }
    Fail("no value " + Cs::FlowText(v));
    return 0;
}

void Runner::Let(const std::string& reg, const Value& v)
{
    uint32_t* r = nullptr;
    if (reg.size() == 2 && reg[0] == 'd' && reg[1] >= '0' && reg[1] <= '7')
    {
        r = &d[static_cast<std::size_t>(reg[1] - '0')];
    }
    else if (reg.size() == 8 && reg.compare(0, 7, "saved_d") == 0 && reg[7] >= '0' && reg[7] <= '7')
    {
        r = &saved[static_cast<std::size_t>(reg[7] - '0')];
    }
    if (!r)
    {
        Fail("no register " + reg);
        return;
    }
    const auto replace = [&](uint32_t value, int size)
    {
        const uint32_t m = Mask(size);
        *r = (*r & ~m) | (value & m);
    };
    if (v.IsInt())
    {
        const int size = DigitsSize(v);
        if (size == 0)
        {
            *r = static_cast<uint32_t>(static_cast<int32_t>(v.number)); // moveq
        }
        else
        {
            replace(static_cast<uint32_t>(v.number), size);
        }
        return;
    }
    if (!v.IsMap())
    {
        Fail("no value " + Cs::FlowText(v));
        return;
    }
    if (const Value* random = v.Find("random"))
    {
        uint32_t value = 0;
        if (Event("random", *random, &value))
        {
            *r = value;
        }
        return;
    }
    if (const Value* from = v.Find("from"))
    {
        int size = 4;
        const uint32_t value = ReadRef(*from, &size);
        replace(value, size);
        return;
    }
    const Value* local = v.Find("local");
    if (!local)
    {
        Fail("no value " + Cs::FlowText(v));
        return;
    }
    uint32_t x = Register(local->text);
    if (v.fields.size() == 1)
    {
        *r = x;
        return;
    }
    const std::string& op = v.fields[1].first;
    const Value& operand = v.fields[1].second;
    if (op == "extend")
    {
        if (operand.IsStr() && operand.text == "w")
        {
            x = (x & 0xFFFF0000u) | (static_cast<uint32_t>(static_cast<int16_t>(static_cast<int8_t>(x & 0xFF))) & 0xFFFF);
        }
        else
        {
            x = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(x & 0xFFFF)));
        }
        *r = x;
        return;
    }
    if (op == "negate")
    {
        *r = 0u - x;
        return;
    }
    int size = 0;
    const uint32_t k = Resolve(operand, &size);
    if (!running)
    {
        return;
    }
    if (size == 0)
    {
        size = 4;
    }
    const uint32_t m = Mask(size);
    uint32_t y = x;
    if (op == "and")
    {
        y = x & (k | ~m);
    }
    else if (op == "or")
    {
        y = x | (k & m);
    }
    else if (op == "xor")
    {
        y = x ^ (k & m);
    }
    else if (op == "add")
    {
        y = (x & ~m) | ((x + k) & m);
    }
    else if (op == "sub")
    {
        y = (x & ~m) | ((x - k) & m);
    }
    else if (op == "times")
    {
        y = (x & 0xFFFF) * (k & 0xFFFF);
    }
    else if (op == "shl")
    {
        y = k >= 32 ? 0 : x << k;
    }
    else if (op == "shr")
    {
        y = k >= 32 ? 0 : x >> k;
    }
    else
    {
        Fail("no operation " + op);
        return;
    }
    *r = y;
}

void Runner::AssignEntity(const Entity& entity, const Value& fields, bool add)
{
    for (const auto& [key, v] : fields.fields)
    {
        if (key == "slot")
        {
            continue;
        }
        if (key == "facing")
        {
            uint32_t rot = world.ReadField(entity, "RotationAndSize", 1);
            if (v.IsMap() && v.Find("keep_size"))
            {
                rot &= 0x3F;
            }
            else if (v.IsMap() && v.Find("or"))
            {
                rot |= Resolve(*v.Find("or")) & 0xC0;
            }
            else
            {
                rot = (rot & 0x3F) | (Resolve(v) & 0xC0);
            }
            world.WriteField(entity, "RotationAndSize", 1, rot & 0xFF);
            continue;
        }
        if (key == "ground_height" && v.IsStr())
        {
            Event("ground_from_heightmap", v);
            continue;
        }
        const FieldSpec* spec = FindField(key);
        if (!spec)
        {
            Fail("no field " + key);
            return;
        }
        const auto read = [&](int size) { return spec->var.empty() ? world.ReadField(entity, spec->field, size) : world.ReadVar(spec->var, size); };
        const auto write = [&](int size, uint32_t value)
        {
            if (spec->var.empty())
            {
                world.WriteField(entity, spec->field, size, value & Mask(size));
            }
            else
            {
                world.WriteVar(spec->var, size, value & Mask(size));
            }
        };
        if (spec->bit >= 0)
        {
            const uint32_t old = read(1);
            const uint32_t bit = 1u << spec->bit;
            const bool on = v.type == Value::Type::BOOL ? v.number != 0 : Resolve(v) != 0;
            write(1, on ? (old | bit) : (old & ~bit));
            continue;
        }
        // (its size the capability check's: WriteSize)
        const int size = WriteSize(*spec, v, add);
        if (add)
        {
            const uint32_t k = Resolve(v);
            write(size, read(size) + k);
            continue;
        }
        if (v.IsMap() && (v.Find("and") || v.Find("or") || v.Find("xor")))
        {
            const std::string& op = v.fields[0].first;
            const uint32_t k = Resolve(v.fields[0].second);
            const uint32_t old = read(size);
            write(size, op == "and" ? (old & k) : op == "or" ? (old | k) : (old ^ k));
            continue;
        }
        write(size, Resolve(v));
    }
}

void Runner::AssignFlags(const Value& spec, bool add)
{
    const Value* low = spec.Find("low");
    const Value* bits = spec.Find("bits");
    const Value* value = spec.Find("value");
    if (!low || !low->IsInt() || !value)
    {
        Fail("a flag_number needs low and value");
        return;
    }
    const int size = bits && bits->IsInt() ? static_cast<int>(bits->number / 8) : 1;
    const int byte = static_cast<int>(low->number / 8);
    uint32_t old = 0;
    for (int k = 0; k < size; ++k)
    {
        old = (old << 8) | world.ReadFlagByte(byte + k);
    }
    uint32_t out = 0;
    if (add)
    {
        out = old + Resolve(*value);
    }
    else if (value->IsMap() && (value->Find("and") || value->Find("or") || value->Find("xor")))
    {
        const std::string& op = value->fields[0].first;
        const uint32_t k = Resolve(value->fields[0].second);
        out = op == "and" ? (old & k) : op == "or" ? (old | k) : (old ^ k);
    }
    else
    {
        out = Resolve(*value);
    }
    for (int k = size - 1; k >= 0; --k)
    {
        world.WriteFlagByte(byte + k, static_cast<uint8_t>(out & 0xFF));
        out >>= 8;
    }
}

void Runner::AssignTop(const std::string& key, const Value& v, bool add)
{
    if (key == "playback")
    {
        Event("playback_word", Locals(v.IsMap() && v.Find("word") ? *v.Find("word") : v));
        return;
    }
    if (key == "room" && v.IsMap())
    {
        Event("room_transition", v);
        return;
    }
    if (key == "ram")
    {
        for (const auto& [name, x] : v.fields)
        {
            int size = 0;
            const uint32_t value = Resolve(x, &size);
            world.WriteVar(VarName(name), size == 0 || size == 4 ? 1 : size, value);
        }
        return;
    }
    for (const TopVar& t : TOP_VARS)
    {
        if (key != t.key)
        {
            continue;
        }
        if (v.IsMap() && !v.Find("local") && !v.Find("from"))
        {
            for (const auto& [name, x] : v.fields)
            {
                const uint32_t old = world.ReadVar(t.var, t.size);
                if (name == "and" || name == "or" || name == "xor")
                {
                    const uint32_t k = Resolve(x);
                    world.WriteVar(t.var, t.size, (name == "and" ? (old & k) : name == "or" ? (old | k) : (old ^ k)) & Mask(t.size));
                    continue;
                }
                const auto bit = Sym(std::string(t.bits) + Upper(name));
                if (!bit || *t.bits == 0)
                {
                    Fail("no bit " + name + " in " + key);
                    return;
                }
                const uint32_t m = 1u << *bit;
                world.WriteVar(t.var, t.size, x.number ? (old | m) : (old & ~m));
            }
            return;
        }
        const uint32_t value = Resolve(v);
        world.WriteVar(t.var, t.size, (add ? world.ReadVar(t.var, t.size) + value : value) & Mask(t.size));
        return;
    }
    Fail("no value " + key);
}

void Runner::Assign(const Value& target, bool add)
{
    if (!target.IsMap())
    {
        Fail("set/add takes a map");
        return;
    }
    for (const auto& [key, v] : target.fields)
    {
        if (!running)
        {
            return;
        }
        if (key == "flag_number")
        {
            AssignFlags(v, add);
            continue;
        }
        const Value* fields = nullptr;
        if (key == "self" || key == "player" || key == "entity" || key == "each" || key == "talker")
        {
            const auto e = EntityOf(key, v, &fields);
            if (e)
            {
                AssignEntity(*e, *fields, add);
            }
            continue;
        }
        AssignTop(key, v, add);
    }
}

bool Runner::Compare(uint32_t value, int size, const Value& want, const char* rel)
{
    int k_size = 0;
    uint32_t k = Resolve(want, &k_size);
    if (k_size != 0 && k_size != 4 && !(want.IsMap() && want.Find("local")))
    {
        size = std::min(size, k_size) == 0 ? k_size : k_size;
    }
    const uint32_t m = Mask(size);
    value &= m;
    k &= m;
    const std::string r = rel;
    if (r == "eq")
    {
        return value == k;
    }
    if (r == "ne")
    {
        return value != k;
    }
    if (r == "min")
    {
        return value >= k;
    }
    if (r == "max")
    {
        return value <= k;
    }
    if (r == "above")
    {
        return value > k;
    }
    if (r == "below")
    {
        return value < k;
    }
    Fail(std::string("no comparison ") + rel);
    return false;
}

bool Runner::TestEntity(const Entity& entity, const Value& fields)
{
    for (const auto& [key, want] : fields.fields)
    {
        if (key == "slot")
        {
            continue;
        }
        const FieldSpec* spec = FindField(key);
        if (!spec)
        {
            Fail("no field " + key);
            return false;
        }
        int size = spec->size;
        // The comparison's own size, from a written immediate
        const Value* k = &want;
        if (want.IsMap() && !want.fields.empty() && !want.Find("from") && !want.Find("local"))
        {
            k = &want.fields[0].second;
        }
        if (const int s = DigitsSize(*k); s != 0 && spec->bit < 0)
        {
            size = s;
        }
        uint32_t value = spec->var.empty() ? world.ReadField(entity, spec->field, size) : world.ReadVar(spec->var, size);
        if (spec->bit >= 0)
        {
            const bool on = (value >> spec->bit) & 1;
            if (on != (want.number != 0))
            {
                return false;
            }
            continue;
        }
        bool ok = true;
        if (want.IsMap() && !want.Find("from") && !want.Find("local"))
        {
            for (const auto& [rel, x] : want.fields)
            {
                if (rel == "one_of")
                {
                    bool any = false;
                    for (const Value& item : x.items)
                    {
                        any = any || Compare(value, size, item, "eq");
                    }
                    ok = ok && any;
                }
                else
                {
                    ok = ok && Compare(value, size, x, rel.c_str());
                }
            }
        }
        else
        {
            ok = Compare(value, size, want, "eq");
        }
        if (!ok)
        {
            return false;
        }
    }
    return true;
}

bool Runner::Test(const Value& t)
{
    if (t.IsStr())
    {
        if (t.text == "placed")
        {
            return placed;
        }
        Fail("no test " + t.text);
        return false;
    }
    if (t.IsList())
    {
        for (const Value& item : t.items)
        {
            if (!Test(item))
            {
                return false;
            }
        }
        return true;
    }
    if (!t.IsMap())
    {
        Fail("no test " + Cs::FlowText(t));
        return false;
    }
    if (const Value* l = t.Find("local"))
    {
        const uint32_t value = Register(l->text);
        for (std::size_t k = 1; k < t.fields.size(); ++k)
        {
            const std::string& rel = t.fields[k].first;
            int size = 0;
            const Value& want = t.fields[k].second;
            Resolve(want, &size);
            if (size == 0)
            {
                size = 4;
            }
            if (rel == "one_of")
            {
                bool any = false;
                for (const Value& item : want.items)
                {
                    int s = 0;
                    Resolve(item, &s);
                    any = any || Compare(value, s == 0 ? 4 : s, item, "eq");
                }
                if (!any)
                {
                    return false;
                }
                continue;
            }
            if (!Compare(value, size, want, rel.c_str()))
            {
                return false;
            }
        }
        return true;
    }
    for (const auto& [key, v] : t.fields)
    {
        bool ok = true;
        if (key == "yes_no")
        {
            ok = (world.ReadVar("g_YesNoPromptResult", 1) != 0) == (v.number != 0);
        }
        else if (key == "flags")
        {
            for (const auto& [which, list] : v.fields)
            {
                for (const Value& flag : list.items)
                {
                    ok = ok && Flag(static_cast<int>(flag.number)) == (which == "set");
                }
            }
        }
        else if (key == "not")
        {
            ok = !Test(v);
        }
        else if (key == "any")
        {
            ok = std::any_of(v.items.begin(), v.items.end(), [&](const Value& x) { return Test(x); });
        }
        else if (key == "all")
        {
            ok = Test(v);
        }
        else if (key == "friday")
        {
            for (const auto& [which, want] : v.fields)
            {
                const uint32_t value = world.ReadVar(which == "next" ? "g_FridayAnimation2" : "g_FridayAnimation1", 1);
                if (want.IsList())
                {
                    ok = ok && std::any_of(want.items.begin(), want.items.end(), [&](const Value& x) { return Word(x) == value; });
                }
                else
                {
                    ok = ok && Word(want) == value;
                }
            }
        }
        else if (key == "self" || key == "player" || key == "entity" || key == "each" || key == "talker")
        {
            const Value* fields = nullptr;
            const auto e = EntityOf(key, v, &fields);
            ok = e && TestEntity(*e, *fields);
        }
        else if (key == "flag_number" || key == "ram")
        {
            // {flag_number: {low, bits, <rel>: k}}
            Value ref = Value::Map({{key, Value()}});
            Value& inner = ref.fields[0].second;
            inner = Value::Map();
            std::vector<std::pair<std::string, Value>> rels;
            for (const auto& f : v.fields)
            {
                if (f.first == "low" || f.first == "bits" || key == "ram")
                {
                    if (key == "ram")
                    {
                        ref.fields[0].second = Value::Str(f.first);
                        rels = f.second.IsMap() ? f.second.fields : std::vector<std::pair<std::string, Value>>{{"eq", f.second}};
                        break;
                    }
                    inner.fields.push_back(f);
                }
                else
                {
                    rels.push_back(f);
                }
            }
            int size = 1;
            const uint32_t value = ReadRef(ref, &size);
            for (const auto& [rel, want] : rels)
            {
                ok = ok && Compare(value, size, want, rel.c_str());
            }
        }
        else
        {
            bool top = false;
            for (const TopVar& tv : TOP_VARS)
            {
                if (key == tv.key)
                {
                    top = true;
                    const uint32_t value = world.ReadVar(tv.var, tv.size);
                    if (v.IsMap())
                    {
                        for (const auto& [rel, want] : v.fields)
                        {
                            const auto bit = Sym(std::string(tv.bits) + Upper(rel));
                            if (bit && *tv.bits != 0 && want.type == Value::Type::BOOL)
                            {
                                ok = ok && (((value >> *bit) & 1) != 0) == (want.number != 0);
                            }
                            else
                            {
                                ok = ok && Compare(value, tv.size, want, rel.c_str());
                            }
                        }
                    }
                    else
                    {
                        ok = Compare(value, tv.size, v, "eq");
                    }
                }
            }
            if (!top)
            {
                Fail("no test " + key);
                return false;
            }
        }
        if (!ok || !running)
        {
            return false;
        }
    }
    return true;
}

void Runner::Dialogue(const Value& operand)
{
    request = DialogueRequest{};
    request.cutscene = static_cast<uint16_t>(index);
    if (operand.IsMap() && operand.Find("id"))
    {
        request.id = static_cast<uint16_t>(Resolve(*operand.Find("id")));
        if (const Value* hold = operand.Find("hold"))
        {
            request.hold = Resolve(*hold);
        }
    }
    else
    {
        request.id = static_cast<uint16_t>(Resolve(operand));
    }
    // LoadCutsceneDialogue's FlushDMACopyQueue: a frame before the box
    phase = Phase::FLUSHED;
    pending = 1;
}

bool Runner::Event(const std::string& name, const Value& operand, uint32_t* value)
{
    if (!world.Supports(name))
    {
        Fail("the engine doesn't run " + name + " yet");
        return false;
    }
    const EventResult r = world.Event(name, Locals(operand));
    if (const std::string fault = world.TakeFault(); !fault.empty())
    {
        Fail(fault);
        return false;
    }
    if (value)
    {
        *value = r.value;
    }
    if (name == "respawn")
    {
        placed = r.value == 1;
        if (r.value == 2)
        {
            // (CSA_0157's d7, 0 after the validation: the dbf that follows this entity's steps falls
            // through) No entity after this one
            for (auto it = stack.rbegin(); it != stack.rend(); ++it)
            {
                if (it->kind == Frame::Kind::EACH)
                {
                    it->end = it->slot;
                    break;
                }
            }
        }
    }
    pending += r.frames;
    world_wait = r.poll;
    return true;
}

bool Runner::Run(const Value& s)
{
    const std::string op = s.Op();
    const Value none;
    const Value& operand = s.IsMap() ? s.fields[0].second : none;
    if (op == "dialogue")
    {
        Dialogue(operand);
        return false;
    }
    if (op == "wait")
    {
        pending = static_cast<int>(Resolve(operand));
        return pending <= 0;
    }
    if (op == "wait_until")
    {
        if (operand.Find("friday") && !world.Supports("friday_wait"))
        {
            Fail("the engine doesn't run Friday's animation yet");
            return false;
        }
        polling = &operand;
        pending = 1;
        return false;
    }
    if (op == "if")
    {
        const bool yes = Test(operand);
        if (!running)
        {
            return false;
        }
        if (const Value* branch = s.Find(yes ? "then" : "else"))
        {
            Frame f;
            f.kind = Frame::Kind::BRANCH;
            f.list = branch;
            stack.push_back(f);
        }
        return true;
    }
    if (op == "repeat")
    {
        const Value* body = operand.Find("do");
        if (!body)
        {
            Fail("repeat has no do");
            return false;
        }
        Frame f;
        f.list = body;
        if (const Value* until = operand.Find("until"))
        {
            f.kind = Frame::Kind::UNTIL;
            f.until = until;
        }
        else
        {
            const Value* count = operand.Find("count");
            f.kind = Frame::Kind::REPEAT;
            const int64_t n = count ? Resolve(*count) : 1;
            f.remaining = n > 0 ? n - 1 : 0;
        }
        stack.push_back(f);
        return true;
    }
    if (op == "for_each_entity")
    {
        const Value* from = operand.Find("from");
        const Value* count = operand.Find("count");
        const Value* body = operand.Find("do");
        if (!from || !count || !body)
        {
            Fail("for_each_entity needs from, count and do");
            return false;
        }
        Frame f;
        f.kind = Frame::Kind::EACH;
        f.list = body;
        f.slot = static_cast<int>(Resolve(*from));
        f.end = f.slot + static_cast<int>(Resolve(*count));
        if ((world.ReadField(Entity{Entity::Kind::SLOT, f.slot}, "X", 1) & 0x80) == 0)
        {
            stack.push_back(f);
        }
        return true;
    }
    if (op == "let")
    {
        for (const auto& [reg, v] : operand.fields)
        {
            Let(reg, v);
        }
        return running ? pending == 0 : false;
    }
    if (op == "set" || op == "add")
    {
        Assign(operand, op == "add");
        return running ? pending == 0 : false;
    }
    if (op == "set_flag" || op == "clear_flag")
    {
        SetFlag(static_cast<int>(Resolve(operand)), op == "set_flag");
        return running;
    }
    if (op == "friday")
    {
        if (operand.IsStr() && operand.text == "hide")
        {
            world.WriteVar("g_FridayAnimation1", 1, 0);
            world.WriteVar("gVDPSprFriday_Y", 2, 0);
            return true;
        }
        for (const auto& [which, v] : operand.fields)
        {
            const auto w = Word(v);
            if (!w)
            {
                Fail("no Friday state " + Cs::FlowText(v));
                return false;
            }
            world.WriteVar(which == "next" ? "g_FridayAnimation2" : "g_FridayAnimation1", 1, *w & 0xFF);
        }
        return true;
    }
    if (op == "label")
    {
        return true;
    }
    if (op == "abandon")
    {
        abandoned = true;
        return true;
    }
    if (op == "return")
    {
        while (!stack.empty())
        {
            const Frame::Kind kind = stack.back().kind;
            stack.pop_back();
            if (kind == Frame::Kind::CALL || kind == Frame::Kind::BODY)
            {
                break;
            }
        }
        return true;
    }
    if (op == "call" || op == "goto")
    {
        std::string target;
        std::string label;
        if (operand.IsStr())
        {
            target = operand.text;
        }
        else if (const Value* h = operand.Find("helper"))
        {
            target = h->text;
        }
        else if (const Value* c = operand.Find("cutscene"))
        {
            target = c->text;
            if (const Value* at = operand.Find("at"))
            {
                label = at->text;
            }
        }
        std::string name;
        const Value* body = BodyOf(target, &name);
        const std::optional<int> lua_target = Cs::CutsceneIndex(target);
        if (!body && lua && lua_target && IsLua(*lua_target) && label.empty())
        {
            // (API 12) A Lua: cutscene: its body, as a call (a goto's routine ends first)
            if (op == "goto")
            {
                while (!stack.empty())
                {
                    const Frame::Kind kind = stack.back().kind;
                    stack.pop_back();
                    if (kind == Frame::Kind::CALL || kind == Frame::Kind::BODY)
                    {
                        break;
                    }
                }
            }
            return EnterLua(*lua_target);
        }
        if (!body)
        {
            Fail("no body for " + target);
            return false;
        }
        Frame::Kind kind = Frame::Kind::CALL;
        if (op == "goto")
        {
            // The routine the goto is in ends: what it jumps to returns to its caller
            while (!stack.empty())
            {
                kind = stack.back().kind;
                stack.pop_back();
                if (kind == Frame::Kind::CALL || kind == Frame::Kind::BODY)
                {
                    break;
                }
            }
        }
        return EnterAt(body, name, label, kind);
    }
    if (op == "respawn")
    {
        return Event("respawn", operand) && pending == 0;
    }
    // Everything else is the world's
    return Event(op, operand) && pending == 0;
}
} // namespace cutscene
