// ai_read_test: the enemy AI's files as the asset loader reads them (CB6: src/assets/EnemyAiFiles,
// entities/enemy_ai/<Module>.yaml and .lua) from in-memory files, liblandstalker's values and
// canonical bodies; and limits.ai under the player's ceiling (script::ApplyCeiling). Needs no ROM or
// archive.
// - good files: every module in Modules' order, stock, its values as given;
// - a body with CRLF line endings is still stock; an edited one (a comment) is a mod's;
// - each refusal names its file: a missing .yaml or .lua, an unknown, missing or repeated key, a value
//   out of range or not an integer, a body whose "-- ai_api: N" header is past the engine's level;
// - limits.ai: unset, no clamp (it is limits.instructions'); set above the ceiling, clamped and logged.
#include "../collision/Check.h"
#include "../combat/AiCorpus.h"

#include "assets/AssetFiles.h"
#include "assets/EnemyAiFiles.h"
#include "script/ScriptLibrary.h"

#include <landstalker/enemy_ai/EnemyAi.h>

#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace
{
    class MemoryFiles : public AssetFiles
    {
    public:
        std::map<std::string, std::string> files;
        std::optional<std::vector<uint8_t>> Read(const std::string& path) const override
        {
            const auto found = files.find(path);
            if (found == files.end())
            {
                return std::nullopt;
            }
            return std::vector<uint8_t>(found->second.begin(), found->second.end());
        }
        std::string GetName() const override { return "memory"; }
    };

    MemoryFiles Good()
    {
        MemoryFiles files;
        for (const std::string& module : Landstalker::EnemyAi::Modules())
        {
            files.files["entities/enemy_ai/" + module + ".yaml"] = Landstalker::EnemyAi::ToYaml(module, ai_corpus::StockParams(module));
            files.files["entities/enemy_ai/" + module + ".lua"] = Landstalker::EnemyAi::CanonicalBody(module);
        }
        return files;
    }

    // The message Read throws, or "" if it reads
    std::string Refusal(const MemoryFiles& files)
    {
        script::ScriptLibrary library;
        try
        {
            EnemyAiFiles::Read(files, library);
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

    void CheckGood()
    {
        script::ScriptLibrary library;
        EnemyAiFiles::Read(Good(), library);
        const auto& modules = Landstalker::EnemyAi::Modules();
        CHECK_EQ(library.ai_bodies.size(), modules.size());
        for (std::size_t i = 0; i < library.ai_bodies.size() && i < modules.size(); ++i)
        {
            const script::ScriptLibrary::AiBody& body = library.ai_bodies[i];
            CHECK(body.name == modules[i]);
            CHECK(body.path == "entities/enemy_ai/" + modules[i] + ".lua");
            CHECK(body.stock);
            CHECK(body.text == body.canonical);
            CHECK(body.params == ai_corpus::StockParams(modules[i]));
        }
        CHECK(!modules.empty() && modules[0] == "ai_common");
    }

    void CheckBodies()
    {
        // CRLF: still stock
        {
            MemoryFiles files = Good();
            std::string& text = files.files["entities/enemy_ai/Orc1.lua"];
            std::string crlf;
            for (const char c : text)
            {
                crlf += c == '\n' ? std::string("\r\n") : std::string(1, c);
            }
            text = crlf;
            script::ScriptLibrary library;
            EnemyAiFiles::Read(files, library);
            CHECK(library.ai_bodies.size() == Landstalker::EnemyAi::Modules().size() && library.ai_bodies[1].stock);
        }
        // A comment added: a mod's, its text kept
        {
            MemoryFiles files = Good();
            files.files["entities/enemy_ai/Orc1.lua"] += "-- mine\n";
            script::ScriptLibrary library;
            EnemyAiFiles::Read(files, library);
            CHECK(library.ai_bodies.size() == Landstalker::EnemyAi::Modules().size() && !library.ai_bodies[1].stock && library.ai_bodies[0].stock);
            CHECK(library.ai_bodies.size() == Landstalker::EnemyAi::Modules().size() && Has(library.ai_bodies[1].text, "-- mine"));
        }
    }

    void CheckRefusals()
    {
        const auto refused = [](const std::string& path, const std::optional<std::string>& text, const std::string& part) {
            MemoryFiles files = Good();
            if (text)
            {
                files.files[path] = *text;
            }
            else
            {
                files.files.erase(path);
            }
            const std::string message = Refusal(files);
            CHECK_MSG(Has(message, path) && Has(message, part), path + ": \"" + message + "\"");
        };
        refused("entities/enemy_ai/Orc1.lua", std::nullopt, "");
        refused("entities/enemy_ai/Orc1.yaml", std::nullopt, "");
        refused("entities/enemy_ai/ai_common.yaml", std::nullopt, "");
        const std::string yaml = Landstalker::EnemyAi::ToYaml("Orc1", ai_corpus::StockParams("Orc1"));
        refused("entities/enemy_ai/Orc1.yaml", yaml + "extra: 1\n", "extra");
        std::string missing = yaml;
        missing.replace(missing.find("detect: {ahead: 0x60, "), std::string("detect: {ahead: 0x60, ").size(), "detect: {");
        refused("entities/enemy_ai/Orc1.yaml", missing, "ahead");
        std::string range = yaml;
        range.replace(range.find("odds: 100\n"), std::string("odds: 100\n").size(), "odds: 70000\n");
        refused("entities/enemy_ai/Orc1.yaml", range, "odds");
        std::string text = yaml;
        text.replace(text.find("odds: 100\n"), std::string("odds: 100\n").size(), "odds: many\n");
        refused("entities/enemy_ai/Orc1.yaml", text, "odds");
        // A key given twice (the YAML reader would keep one of them, silently)
        refused("entities/enemy_ai/Orc1.yaml", yaml + "detect: {ahead: 0x61, behind: 0x20, side: 0x30}\n", "repeated key detect");
        // A body written for a kit level past the engine's (its header): refused, not a missing
        // method at its first call; one without a header is a mod's, and reads
        const std::string body = Landstalker::EnemyAi::CanonicalBody("Orc1");
        const std::string past = std::to_string(script::API_LEVEL + 1);
        refused("entities/enemy_ai/Orc1.lua", "-- ai_api: " + past + "\n" + body.substr(body.find('\n') + 1),
                "is written for ai_api " + past + ": this engine's Lua API levels are 1 to " + std::to_string(script::API_LEVEL));
        refused("entities/enemy_ai/Orc1.lua", "-- ai_api: ten\n" + body.substr(body.find('\n') + 1), "its header's level isn't a number");
        {
            MemoryFiles files = Good();
            files.files["entities/enemy_ai/Orc1.lua"] = "-- ai_api: " + std::to_string(script::API_LEVEL) + "\n" + body.substr(body.find('\n') + 1);
            CHECK(Refusal(files).empty());
            files.files["entities/enemy_ai/Orc1.lua"] = body.substr(body.find('\n') + 1);
            CHECK(Refusal(files).empty());
        }
        CHECK(Refusal(Good()).empty());
    }

    void CheckCeiling()
    {
        script::Ceiling ceiling;
        ceiling.instructions = 5000;
        {
            script::ScriptLibrary::Limits limits;
            limits.instructions = 1000;
            const auto messages = script::ApplyCeiling(limits, ceiling);
            CHECK(messages.empty());
            CHECK(!limits.ai);
        }
        {
            script::ScriptLibrary::Limits limits;
            limits.instructions = 1000;
            limits.ai = 1000000;
            const auto messages = script::ApplyCeiling(limits, ceiling);
            CHECK_EQ(messages.size(), std::size_t{1});
            CHECK(messages.size() == 1 && Has(messages[0], "limits.ai is 1000000"));
            CHECK(limits.ai && *limits.ai == script::Limit(5000));
        }
    }
}

int main()
{
    CheckGood();
    CheckBodies();
    CheckRefusals();
    CheckCeiling();
    std::printf("ai_read_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
