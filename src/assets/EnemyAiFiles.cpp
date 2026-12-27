#include "EnemyAiFiles.h"
#include "AssetFiles.h"

#include <landstalker/enemy_ai/EnemyAi.h>

#include <stdexcept>
#include <string>
#include <string_view>

namespace EnemyAiFiles
{
    void Read(const AssetFiles& files, script::ScriptLibrary& library)
    {
        namespace ai = Landstalker::EnemyAi;
        std::vector<script::ScriptLibrary::AiBody> bodies;
        for (const std::string& module : ai::Modules())
        {
            script::ScriptLibrary::AiBody body;
            body.name = module;
            body.path = FOLDER + module + ".lua";
            const std::string values_path = FOLDER + module + ".yaml";
            const auto values = files.Read(values_path);
            if (!values)
            {
                throw std::runtime_error(values_path + " in " + files.GetName() + " is missing");
            }
            try
            {
                body.params = ai::FromYaml(module, std::string(values->begin(), values->end()));
            }
            catch (const std::exception& e)
            {
                throw std::runtime_error(values_path + " in " + files.GetName() + ": " + e.what());
            }
            const auto text = files.Read(body.path);
            if (!text)
            {
                throw std::runtime_error(body.path + " in " + files.GetName() + " is missing");
            }
            body.text.assign(text->begin(), text->end());
            // Its header's level (a body's first line "-- ai_api: N", the kit level it is written
            // for): one past this engine's API is refused, rather than failing on a missing method
            constexpr std::string_view HEADER = "-- ai_api: ";
            if (body.text.compare(0, HEADER.size(), HEADER) == 0)
            {
                const std::size_t end = body.text.find_first_of("\r\n", HEADER.size());
                const std::string level = body.text.substr(HEADER.size(), end == std::string::npos ? std::string::npos : end - HEADER.size());
                if (level.empty() || level.size() > 9 || level.find_first_not_of("0123456789") != std::string::npos)
                {
                    throw std::runtime_error(body.path + " in " + files.GetName() + ": its header's level isn't a number (\"" +
                                             std::string(HEADER) + level + "\")");
                }
                if (std::stoi(level) > script::API_LEVEL)
                {
                    throw std::runtime_error(body.path + " in " + files.GetName() + " is written for ai_api " + level +
                                             ": this engine's Lua API levels are 1 to " + std::to_string(script::API_LEVEL));
                }
            }
            body.canonical = ai::CanonicalBody(module);
            body.stock = !ai::CheckBody(module, body.text).has_value();
            bodies.push_back(std::move(body));
        }
        library.ai_bodies = std::move(bodies);
    }
}
