// tests/cutscenes/CutsceneCensus.cpp: which of an archive's cutscenes the engine refuses in play,
// and why (RoomSession::CutsceneMissing: the capability check, a step or form the session doesn't
// run), against a golden file: every release's list must be the golden's. A cutscene that stops
// being refused (or starts) shows here, so the list of what runs and what stops is kept true.
// Then those the talks' scripts queue (every Cutscene: word and QueueCutscene: of the archive's
// dialogue/) that break the rule for a talk's (RoomSession::TalkRuleMissing), whether the engine runs
// the rest of them or not.
//
// Usage: cutscene_census_test --golden FILE ARCHIVE.zip... | --print ARCHIVE.zip
// (the archives are the user's: not run by ctest; the data checks run it)
#include "AssetSource.h"
#include "RoomSession.h"
#include "TextFont.h"
#include "dialogue/ScriptRunner.h"
#include "dialogue/TextPrinter.h"
#include "../collision/Check.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
    // The cutscenes the scripts queue (g_PendingCutsceneAction), in order. A sign's aren't told
    // from an entity's: the one that loads a room (210) has no sign's way to it.
    std::set<uint16_t> Queued(const Landstalker::Dialogue::DialogueData& data)
    {
        namespace D = Landstalker::Dialogue;
        std::set<uint16_t> ids;
        for (const D::Word& word : data.script)
        {
            if (word.kind == D::Word::Kind::CUTSCENE)
            {
                ids.insert(word.value);
            }
        }
        for (const auto* functions : {&data.character_functions, &data.cutscene_functions, &data.shop_functions, &data.special_item_functions})
        {
            for (const D::Function& function : *functions)
            {
                for (const D::Statement& statement : function.statements)
                {
                    if (statement.kind == D::Statement::Kind::QUEUE_CUTSCENE)
                    {
                        ids.insert(static_cast<uint16_t>(statement.operand.value));
                    }
                }
            }
        }
        return ids;
    }

    // "NNN reason" for each cutscene refused, in order
    std::vector<std::string> Census(const std::string& archive)
    {
        const auto assets = OpenAssetSource(archive);
        if (!assets->GetCutscenesError().empty())
        {
            throw std::runtime_error(archive + ": the cutscenes don't read: " + assets->GetCutscenesError());
        }
        RoomEntities::Data entity_data;
        entity_data.behaviours = assets->GetBehaviours();
        auto state = std::make_shared<GameState>(std::make_shared<const GameStateRules>(assets->GetGameStateRules()),
                                                 [](uint16_t) -> uint8_t { return 9; });
        RoomSession session([](uint16_t) -> RoomGraphics { throw std::runtime_error("no rooms"); }, assets->GetPhysicsRules(),
                            assets->GetInputPlaybackRules(), assets->GetRoomMusic(), entity_data, state);
        session.SetCutscenes(std::shared_ptr<const Landstalker::Cutscenes::CutsceneSet>(assets, &assets->GetCutscenes()));
        // The cutscene dialogues as play runs them (the archive's dialogue/, the script textbox): a
        // cutscene whose dialogue needs what the session hasn't would be refused for it
        if (!assets->GetDialogueError().empty())
        {
            throw std::runtime_error(archive + ": the dialogue scripts don't read: " + assets->GetDialogueError());
        }
        session.SetDialogue(std::shared_ptr<const Landstalker::Dialogue::DialogueData>(assets, &assets->GetDialogue()),
                            dialogue::MakeGainItemRules(assets->GetActionRules().gain_item), {});
        dialogue::TextPrinter text(assets, std::make_shared<TextFont>(16, 15));
        session.SetScriptText(&text);
        std::vector<std::string> out;
        const std::size_t count = assets->GetCutscenes().cutscenes.size();
        for (std::size_t id = 0; id < count; ++id)
        {
            const std::string why = session.CutsceneMissing(static_cast<uint16_t>(id));
            if (!why.empty())
            {
                char line[32];
                std::snprintf(line, sizeof line, "%03zu ", id);
                out.push_back(line + why);
            }
        }
        out.push_back("refused " + std::to_string(out.size()) + " of " + std::to_string(count));
        std::size_t queued = 0, refused = 0;
        for (const uint16_t id : Queued(assets->GetDialogue()))
        {
            if (id >= count)
            {
                continue; // ($3FF: none)
            }
            ++queued;
            const std::string why = session.TalkRuleMissing(id, false, false);
            if (!why.empty())
            {
                char line[32];
                std::snprintf(line, sizeof line, "talk %03u ", static_cast<unsigned>(id));
                out.push_back(line + why);
                ++refused;
            }
        }
        out.push_back("talk refused " + std::to_string(refused) + " of " + std::to_string(queued));
        return out;
    }
} // namespace

int main(int argc, char** argv)
{
    const std::vector<std::string> args(argv + 1, argv + argc);
    if (args.size() == 2 && args[0] == "--print")
    {
        for (const std::string& line : Census(args[1]))
        {
            std::printf("%s\n", line.c_str());
        }
        return 0;
    }
    if (args.size() < 3 || args[0] != "--golden")
    {
        std::fprintf(stderr, "usage: %s --golden FILE ARCHIVE.zip... | --print ARCHIVE.zip\n", argv[0]);
        return 2;
    }
    std::vector<std::string> golden;
    {
        std::ifstream in(args[1]);
        CHECK_MSG(static_cast<bool>(in), "the golden file " + args[1] + " opens");
        std::string line;
        while (std::getline(in, line))
        {
            if (!line.empty() && line[0] != '#')
            {
                golden.push_back(line);
            }
        }
    }
    for (std::size_t i = 2; i < args.size(); ++i)
    {
        std::vector<std::string> found;
        try
        {
            found = Census(args[i]);
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, e.what());
            continue;
        }
        std::size_t differ = 0;
        for (std::size_t k = 0; k < std::max(found.size(), golden.size()); ++k)
        {
            const std::string a = k < found.size() ? found[k] : "(none)";
            const std::string b = k < golden.size() ? golden[k] : "(none)";
            if (a != b && differ++ < 10)
            {
                std::printf("  %s: engine %s, golden %s\n", args[i].c_str(), a.c_str(), b.c_str());
            }
        }
        CHECK_MSG(differ == 0, args[i] + ": the refused cutscenes are the golden's (" + std::to_string(differ) + " lines differ)");
        for (const std::string& line : found)
        {
            if (line.find("refused ") == 0 || line.find("talk refused ") == 0)
            {
                std::printf("%s: %s\n", args[i].c_str(), line.c_str());
            }
        }
    }
    std::printf("cutscene_census_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed ? 1 : 0;
}
