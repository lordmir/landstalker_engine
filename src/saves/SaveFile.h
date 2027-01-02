#ifndef _SAVES_SAVE_FILE_H_
#define _SAVES_SAVE_FILE_H_

#include "script/ScriptLibrary.h"
#include "state/GameState.h"

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class AssetSource;

// A save as text (docs/save_format.md): what the game saves of its state (SaveGameRamPtrs,
// savegame.asm) and the scripts' saved values. Rooms go by name and chests by their place in their
// room's list, so that a save works in every release and in a mod that adds some.
namespace saves
{
    // Why a text can't be read: the key and what is wrong with it
    struct SaveError : std::runtime_error
    {
        using std::runtime_error::runtime_error;
    };

    // What a save holds that this archive doesn't have: kept beside the state, and written back as it came
    struct Kept
    {
        std::map<std::string, std::string> values;    // Scripts' values, by key ("lua.<name>"), as text
        std::map<std::string, std::set<int>> chests;  // Opened chests: a room, and places in its list
        bool operator==(const Kept&) const = default;
    };

    struct Loaded
    {
        GameState state; // New: its transient empty but for the last hit's strength
        Kept kept;
        // What was changed or kept, a line each: counts lowered, chests this archive hasn't, values that don't fit
        std::vector<std::string> log;
    };

    // What an archive has, as far as a save names it
    struct SaveArchive
    {
        // A new game's state: the sizes, and the items' maximum counts
        std::shared_ptr<const GameState> new_game;
        // Where in its cell a load puts the player (InitLoadGameState)
        int sub_x = 0;
        int sub_y = 0;
        std::vector<std::string> rooms;  // Names, by index
        std::vector<std::size_t> chests; // How many each room's list has (AssetSource::ChestTable::counts)
        std::vector<std::string> items;  // Names, by item, for the comments
        // The items each slot can wear, in GameState::equipped's order: the equip menu's rows
        std::array<std::set<uint16_t>, 4> worn;
        std::vector<script::ScriptLibrary::Variable> variables; // lua.yaml's
    };
    // Throws std::runtime_error saying why if no game can be played from assets
    SaveArchive DescribeArchive(const AssetSource& assets);

    class SaveFile
    {
    public:
        // The format's version this engine writes, and the newest it reads
        static constexpr unsigned VERSION = 1;

        explicit SaveFile(const AssetSource& assets); // DescribeArchive's
        explicit SaveFile(SaveArchive archive);

        // The save of state, where the player is captured (GameRules::CaptureLocation). place: the
        // loaded room's display name for the comment, or "". Throws a std::exception if state has a
        // room or item the archive hasn't.
        std::string Write(const GameState& state, const Kept& kept, std::string_view place) const;
        // Strict: throws SaveError for anything that isn't a whole, right save of this archive
        Loaded Read(std::string_view text) const;
        // What reading state's save gives: state without what isn't saved
        GameState AsLoaded(const GameState& state) const;

    private:
        using Variable = script::ScriptLibrary::Variable;
        // The saved variable of a key ("lua.<name>"), or nullptr
        const Variable* FindSaved(std::string_view key) const;
        uint16_t RoomIndex(const std::string& name, const std::string& where) const;

        SaveArchive archive;
        // The saved variables' places in the archive's, by key
        std::map<std::string, std::size_t, std::less<>> saved;
        // Each chest number's room and place in its list
        std::vector<std::pair<uint16_t, int>> chest_places;
    };
}

#endif // _SAVES_SAVE_FILE_H_
