#include "DialogueFiles.h"

#include <map>
#include <stdexcept>

namespace DialogueFiles {

namespace D = Landstalker::Dialogue;

Landstalker::Dialogue::DialogueData Read(const AssetFiles& files, const std::vector<std::string>& room_names, int flag_count, int item_count)
{
    std::map<std::string, int64_t> indices;
    for (std::size_t i = 0; i < room_names.size(); ++i)
    {
        indices.emplace(room_names[i], static_cast<int64_t>(i));
    }
    D::RoomNames rooms;
    rooms.name = [&room_names](int64_t room) -> std::optional<std::string>
    {
        return room >= 0 && room < static_cast<int64_t>(room_names.size()) ? std::optional<std::string>(room_names[room]) : std::nullopt;
    };
    rooms.index = [&indices](const std::string& name) -> std::optional<int64_t>
    {
        const auto it = indices.find(name);
        return it == indices.cend() ? std::nullopt : std::optional<int64_t>(it->second);
    };
    std::map<std::string, std::string> found;
    for (const char* path : { D::SCRIPT_FILE, D::CHARACTERS_FILE, D::CUTSCENES_FILE, D::SHOPS_FILE, D::PROGRESS_FILE, D::RULES_FILE })
    {
        const auto bytes = files.Read(path);
        if (!bytes)
        {
            throw std::runtime_error(std::string(path) + " is missing from " + files.GetName());
        }
        found.emplace(path, std::string(bytes->begin(), bytes->end()));
    }
    if (const auto articles = files.Read(D::ARTICLES_FILE))
    {
        found.emplace(D::ARTICLES_FILE, std::string(articles->begin(), articles->end()));
    }
    const std::string where = " in " + files.GetName();
    D::DialogueData data;
    try
    {
        data = D::AllFromYaml(found, rooms);
    }
    catch (const std::exception& e)
    {
        throw std::runtime_error(e.what() + where);
    }
    if (const auto raw = D::FirstRaw(data))
    {
        // Kept so that a ROM's or disassembly's unknown code can be written back, but nothing here
        // can run it
        throw std::runtime_error(*raw + where + " is raw code: the engine runs only dialogue written as statements");
    }
    // The archive's limits: the flags and items the game state holds
    const auto flag = [&](int64_t f, const std::string& what) {
        if (f < 0 || f >= flag_count)
        {
            throw std::runtime_error(what + where + ": flag " + std::to_string(f) + " is past the game state's " + std::to_string(flag_count));
        }
    };
    const auto item = [&](int64_t i, const std::string& what) {
        if (i < 0 || i >= item_count)
        {
            throw std::runtime_error(what + where + ": item " + std::to_string(i) + " is past the game state's " + std::to_string(item_count));
        }
    };
    for (std::size_t i = 0; i < data.script.size(); ++i)
    {
        const auto& w = data.script[i];
        if (w.kind == D::Word::Kind::SET_FLAG)
        {
            flag(w.value, std::string(D::SCRIPT_FILE) + " word " + std::to_string(i));
        }
    }
    for (const auto& q : data.progress)
    {
        for (const auto& f : q.flags)
        {
            flag(f.flag, D::PROGRESS_FILE);
        }
    }
    const std::pair<const std::vector<D::Function>*, const char*> lists[] = { { &data.character_functions, D::CHARACTERS_FILE },
        { &data.cutscene_functions, D::CUTSCENES_FILE }, { &data.shop_functions, D::SHOPS_FILE }, { &data.special_item_functions, D::SHOPS_FILE } };
    for (const auto& [list, file] : lists)
    {
        for (const auto& fn : *list)
        {
            for (const auto& s : fn.statements)
            {
                const std::string what = std::string(file) + " " + fn.name;
                if ((s.kind == D::Statement::Kind::SET_FLAG_ONCE || s.kind == D::Statement::Kind::CHECK_FLAG ||
                        (s.kind == D::Statement::Kind::SET_FLAG && s.operand.kind == D::Operand::Kind::NUMBER)))
                {
                    flag(s.operand.value, what);
                }
                if (s.kind == D::Statement::Kind::IF && s.test.operand.kind == D::Operand::Kind::NUMBER)
                {
                    if (s.test.kind == D::Test::Kind::FLAG)
                    {
                        flag(s.test.operand.value, what);
                    }
                    else if (s.test.kind == D::Test::Kind::ITEM || s.test.kind == D::Test::Kind::ROOM_FOR)
                    {
                        item(s.test.operand.value, what);
                    }
                }
                if (s.kind == D::Statement::Kind::TAKE_ITEM)
                {
                    item(s.operand.value, what);
                }
            }
        }
    }
    for (const auto& s : data.special_items)
    {
        item(s.item, D::SHOPS_FILE);
    }
    return data;
}

} // namespace DialogueFiles
