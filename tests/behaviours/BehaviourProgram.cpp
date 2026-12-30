// behaviour_program_tests: the behaviour program the engine runs entities' scripts from
// (src/BehaviourProgram) and its making from an archive's scripts (src/assets/BehaviourScripts),
// on hand-made programs and scripts. Needs no ROM or archive.
// - script starts are the sums of the lengths before them, an empty script starts where the next
//   one does, and a script without an ending runs on into the next one's bytes;
// - records, command numbers and the locations named in messages;
// - a program is refused, saying where, if a script doesn't divide into whole records of known
//   commands, a goto doesn't land on a record of its own script, or the lengths don't add up;
// - the command table liblandstalker gives (sizes, goto targets), and the five commands only the
//   game's code sets, which an archive's scripts may not hold;
// - an archive's 1024 scripts packed as the game packs them, and refused, naming the file, if one
//   holds another's Index, a command the archive may not hold, more than 255 bytes, or isn't valid.
// Exits 1 if a check fails.

#include "../collision/Check.h"

#include "BehaviourProgram.h"
#include "BehaviourScripts.h"

#include <cstdio>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
    // What f throws, or "" if it doesn't
    std::string Thrown(const std::function<void()>& f)
    {
        try
        {
            f();
        }
        catch (const std::exception& e)
        {
            return e.what();
        }
        return {};
    }

    bool Has(const std::string& text, const std::string& part)
    {
        return text.find(part) != std::string::npos;
    }

    // $00 Stop (1 byte), $01 Wait (2 bytes), $02 Go (2 bytes, a goto)
    BehaviourProgram::Commands HandCommands()
    {
        BehaviourProgram::Commands commands;
        commands[0x00] = BehaviourProgram::Command{"Stop", 1, 0};
        commands[0x01] = BehaviourProgram::Command{"Wait", 2, 0};
        commands[0x02] = BehaviourProgram::Command{"Go", 2, 1};
        return commands;
    }

    void CheckLayout()
    {
        // Script 0: Wait 5, Stop. Script 1: empty. Script 2: Stop, Stop (no ending of its own: runs
        // on into script 3). Script 3: Wait 7, Go -2 (to its Wait).
        const BehaviourProgram program({3, 0, 2, 4}, {0x01, 0x05, 0x00, 0x00, 0x00, 0x01, 0x07, 0x02, 0xFE}, HandCommands(),
                                       {"First", "Empty", "Runs on", "Loop"});
        CHECK(program.GetScriptCount() == 4);
        CHECK(program.GetSize() == 9);
        CHECK(program.GetScriptStart(0) == 0 && program.GetScriptStart(1) == 3 && program.GetScriptStart(2) == 3 && program.GetScriptStart(3) == 5);
        CHECK_MSG(program.GetScriptStart(1) == program.GetScriptStart(2), "an empty script starts where the next does");
        CHECK(program.GetScriptSize(1) == 0 && program.GetScriptSize(3) == 4);
        CHECK_MSG(program.GetScriptStart(2) + program.GetScriptSize(2) == program.GetScriptStart(3),
                  "a script's bytes end where the next one's start");
        CHECK(program.GetByte(7) == 0x02 && program.GetByte(8) == 0xFE);
        CHECK_MSG(program.GetByte(9) == 0 && program.GetByte(1000) == 0, "past the end reads 0");
        CHECK(program.GetRecordCount() == 6);
        CHECK(program.IsRecordStart(0) && !program.IsRecordStart(1) && program.IsRecordStart(2) && program.IsRecordStart(5) &&
              !program.IsRecordStart(6) && program.IsRecordStart(7) && !program.IsRecordStart(9));
        CHECK(program.GetCommand(0x02) && program.GetCommand(0x02)->target == 1 && !program.GetCommand(0x03));
        CHECK(program.GetDisplayName(3) == "Loop" && BehaviourProgram::GetScriptName(3) == "Behaviour003" &&
              BehaviourProgram::GetScriptName(1023) == "Behaviour1023");
        CHECK_MSG(Thrown([&] { program.GetScriptStart(4); }) != "", "a script the program doesn't have is refused");

        const auto at3 = program.Locate(3);
        CHECK_MSG(at3 && at3->script == 2 && at3->offset == 0 && at3->command == 1, "a byte is in the non-empty script starting there");
        const auto at6 = program.Locate(6);
        CHECK_MSG(at6 && at6->script == 3 && at6->offset == 1 && at6->command == 0, "a parameter's byte has no command number");
        const auto at7 = program.Locate(7);
        CHECK(at7 && at7->script == 3 && at7->offset == 2 && at7->command == 2);
        CHECK(!program.Locate(9));
        CHECK_MSG(program.Describe(7) == "Behaviour003 (Loop) command 2, Go", program.Describe(7));
        CHECK_MSG(program.Describe(6) == "Behaviour003 (Loop) byte 1", program.Describe(6));
        CHECK_MSG(Has(program.Describe(9), "past"), program.Describe(9));

        // Without names, the scripts' own
        const BehaviourProgram plain({1}, {0x00}, HandCommands());
        CHECK(plain.GetDisplayName(0) == "Behaviour000" && plain.Describe(0) == "Behaviour000 command 1, Stop");
    }

    void CheckRefusals()
    {
        const auto refused = [](std::vector<std::size_t> lengths, std::vector<uint8_t> bytes, const std::string& part, const std::string& what)
        {
            const std::string error = Thrown([&] { BehaviourProgram(lengths, bytes, HandCommands()); });
            CHECK_MSG(Has(error, part), what + " is refused (" + error + ")");
        };
        refused({}, {}, "no scripts", "a program of no scripts");
        refused({2}, {0x00}, "Behaviour000", "a script past the bytes");
        refused({1}, {0x00, 0x00}, "1 of its 2", "bytes after the scripts");
        refused({2}, {0x00, 0x09}, "Behaviour000 byte 1: $09", "an unknown command");
        refused({2, 1}, {0x00, 0x01, 0x05}, "Behaviour000 byte 1: Wait is cut short", "a record cut short by its script's end");
        refused({1, 2}, {0x00, 0x02, 0xFF}, "Behaviour001 command 1: Go", "a goto into the script before");
        refused({2, 1}, {0x02, 0x02, 0x00}, "Behaviour000 command 1: Go", "a goto into the script after");
        refused({4}, {0x01, 0x00, 0x02, 0xFF}, "Behaviour000 command 2: Go", "a goto into a record's parameter");
        refused({2}, {0x02, 0x40}, "Behaviour000 command 1: Go", "a goto past the end");
        CHECK_MSG(Has(Thrown([] { BehaviourProgram({1}, {0x00}, HandCommands(), {"a", "b"}); }), "2 names"), "a name per script");
        BehaviourProgram::Commands bad = HandCommands();
        bad[0x03] = BehaviourProgram::Command{"Bad", 2, 2};
        CHECK_MSG(Thrown([&] { BehaviourProgram({1}, {0x00}, bad); }) != "", "a command whose target is past its record");
        // A goto to itself is a record of its script
        CHECK(Thrown([] { BehaviourProgram({2}, {0x02, 0x00}, HandCommands()); }) == "");
    }

    void CheckEnemyAi()
    {
        BehaviourData data{BehaviourProgram({1}, {0x00}, HandCommands()), {}, {4, 5, 200}};
        CHECK(data.FindEnemyAi(4) == 0u && data.FindEnemyAi(200) == 2u);
        CHECK(!data.FindEnemyAi(6));
        CHECK_MSG(!data.FindEnemyAi(0x104), "a type with bit 8 set isn't the byte type");
    }

    void CheckCommands()
    {
        const auto commands = GetBehaviourCommands();
        int known = 0;
        for (std::size_t id = 0; id < commands.size(); ++id)
        {
            known += commands[id].has_value();
        }
        CHECK_MSG(known == 0x68, "liblandstalker's 104 commands, $00-$67 (" + std::to_string(known) + ")");
        CHECK(commands[0x67] && !commands[0x68] && !commands[0xFF]);
        const auto check = [&](uint8_t id, const char* name, uint8_t size, uint8_t target)
        {
            CHECK_MSG(commands[id] && commands[id]->name == name && commands[id]->size == size && commands[id]->target == target,
                      std::string(name) + "'s record");
        };
        check(0x00, "Pause", 2, 0);
        check(0x01, "MoveTimed", 2, 0);
        check(0x12, "GoToInstruction", 2, 1);
        check(0x2B, "RunSpecialAI", 1, 0);
        check(0x2A, "MoveRandomTime", 3, 0);
        for (const int id : {0x10, 0x16, 0x2D, 0x2F, 0x32})
        {
            CHECK_MSG(!IsArchiveBehaviourCommand(id) && commands[static_cast<std::size_t>(id)], "command " + std::to_string(id) + " is the game's own");
        }
        for (const int id : {0x00, 0x11, 0x12, 0x2B, 0x2E, 0x67})
        {
            CHECK_MSG(IsArchiveBehaviourCommand(id), "command " + std::to_string(id) + " may be in a script");
        }
        CHECK(!IsArchiveBehaviourCommand(-1) && !IsArchiveBehaviourCommand(0x68));
        CHECK(BehaviourScriptCount() == 1024);
    }

    std::string Document(std::size_t id, const std::string& script)
    {
        return "Index: " + std::to_string(id) + "\nName: \"Script " + std::to_string(id) + "\"\nScript:" + script + "\n";
    }

    struct Archive
    {
        std::vector<std::string> documents;
        std::vector<std::string> paths;
    };

    // Script 1 loops (MoveTimed 16, Pause 64, GoTo 1); script 3 runs on into 4 (MoveTimed 2);
    // script 4 stops; the rest are empty
    Archive HandArchive()
    {
        Archive archive;
        for (std::size_t id = 0; id < 1024; ++id)
        {
            std::string script = " []";
            if (id == 1)
            {
                script = "\n- MoveTimed:\n    Ticks: 16\n- Pause:\n    Ticks: 64\n- GoToInstruction:\n    Command: 1";
            }
            else if (id == 3)
            {
                script = "\n- MoveTimed:\n    Ticks: 2";
            }
            else if (id == 4)
            {
                script = "\n- DespawnEntity";
            }
            archive.documents.push_back(Document(id, script));
            archive.paths.push_back("entities/behaviours/" + BehaviourProgram::GetScriptName(id) + ".yaml");
        }
        return archive;
    }

    void CheckPack()
    {
        const Archive archive = HandArchive();
        const BehaviourProgram program = PackBehaviourScripts(archive.documents, archive.paths);
        CHECK(program.GetScriptCount() == 1024);
        CHECK(program.GetScriptStart(0) == 0 && program.GetScriptStart(1) == 0 && program.GetScriptSize(1) == 6);
        CHECK(program.GetScriptStart(2) == 6 && program.GetScriptStart(3) == 6 && program.GetScriptStart(4) == 8);
        CHECK(program.GetScriptStart(5) == 9 && program.GetScriptStart(1023) == 9 && program.GetSize() == 9);
        const std::vector<uint8_t> bytes = {0x01, 0x10, 0x00, 0x40, 0x12, 0xFC, 0x01, 0x02, 0x3E};
        CHECK_MSG(program.GetBytes() == bytes, "the scripts packed as the game's table holds them (a goto relative to its own byte)");
        CHECK(program.GetDisplayName(1) == "Script 1");
        CHECK_MSG(program.Describe(4) == "Behaviour001 (Script 1) command 3, GoToInstruction", program.Describe(4));

        const auto refused = [&](std::size_t id, const std::string& document, const std::string& part, const std::string& what)
        {
            Archive changed = archive;
            changed.documents[id] = document;
            const std::string error = Thrown([&] { PackBehaviourScripts(changed.documents, changed.paths); });
            CHECK_MSG(Has(error, part), what + " is refused (" + error + ")");
        };
        refused(5, Document(6, " []"), "Behaviour005.yaml holds Index 6", "a file holding another script's Index");
        refused(5, Document(5, "\n- Loot"), "Behaviour005.yaml: command 1, Loot", "a command only the game's code sets");
        refused(5, Document(5, "\n- MoveTimed:\n    Ticks: 1\n- ThrownObject:\n    ThrowPhase: 0"), "command 2, ThrownObject",
                "ThrownObject");
        refused(5, Document(5, "\n- NoSuchCommand"), "Behaviour005.yaml", "an unknown command");
        refused(5, Document(5, "\n- MoveTimed:\n    Ticks: 256"), "Behaviour005.yaml", "a parameter out of range");
        refused(5, Document(5, "\n- GoToInstruction:\n    Command: 2"), "Behaviour005.yaml", "a goto past the script's commands");
        refused(5, Document(5, " []") + "Extra: 1\n", "Behaviour005.yaml", "an unknown key");
        refused(5, "Index: [\n", "Behaviour005.yaml", "malformed YAML");
        std::string long_script;
        for (int i = 0; i < 128; ++i)
        {
            long_script += "\n- MoveTimed:\n    Ticks: 1";
        }
        refused(5, Document(5, long_script), "don't fit", "a script of 256 bytes");

        Archive short_archive = archive;
        short_archive.documents.pop_back();
        short_archive.paths.pop_back();
        CHECK_MSG(Has(Thrown([&] { PackBehaviourScripts(short_archive.documents, short_archive.paths); }), "1023 behaviour scripts"),
                  "1023 scripts are refused");
        Archive no_path = archive;
        no_path.paths.pop_back();
        CHECK(Thrown([&] { PackBehaviourScripts(no_path.documents, no_path.paths); }) != "");
    }
}

int main()
{
    const std::pair<const char*, void (*)()> parts[] = {
        {"layout", CheckLayout}, {"refusals", CheckRefusals}, {"enemy AI", CheckEnemyAi}, {"commands", CheckCommands}, {"pack", CheckPack}};
    for (const auto& [name, part] : parts)
    {
        try
        {
            part();
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, std::string(name) + " threw: " + e.what());
        }
    }
    std::printf("behaviour_program_tests: %d checks, %d failed\n", check::passed + check::failed, check::failed);
    return check::failed ? 1 : 0;
}
