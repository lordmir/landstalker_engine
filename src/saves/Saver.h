#ifndef _SAVES_SAVER_H_
#define _SAVES_SAVER_H_

#include "SaveFile.h"
#include "SaveStore.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

// What the Record Book's SaveGame talks to (RunShopDialogue's script): the game's state saved to the
// slot being played
namespace saves
{
    enum class SaveStep
    {
        WAITING,
        SAVED,
        FAILED
    };

    class Saver
    {
    public:
        virtual ~Saver() = default;
        // Starts saving state, where the player is captured and their pending hit stored. Never
        // throws: what goes wrong is Step's answer.
        virtual void Begin(const GameState& state) = 0;
        // How the save stands: asked once a frame, the first time in Begin's
        virtual SaveStep Step() = 0;
    };

    // To files, at once. The text is read back and compared with the state before it replaces
    // anything, so a fault in the writer can't cost a good save.
    class FileSaver : public Saver
    {
    public:
        // store: on a durable storage (script::FileStorage), or a power cut can cost the save replaced.
        // place: the loaded room's display name, given its index, or "": a comment in the file. The
        // game is saved without it if it throws.
        // log: what went wrong, a line.
        FileSaver(std::shared_ptr<const SaveFile> file, std::shared_ptr<SaveStore> store, std::function<std::string(uint16_t room)> place,
                  std::function<void(const std::string&)> log);

        // The slot being played, and what its save holds that the archive doesn't have
        // (SaveFile::Read's). Without a slot every save fails.
        void SetSlot(std::optional<int> slot, Kept kept = {});

        void Begin(const GameState& state) override;
        SaveStep Step() override { return answer; }

    private:
        // Throws saying why if it can't be saved: the slot is as it was
        void Save(const GameState& state);

        std::shared_ptr<const SaveFile> file;
        std::shared_ptr<SaveStore> store;
        std::function<std::string(uint16_t)> place;
        std::function<void(const std::string&)> log;
        std::optional<int> slot;
        Kept kept;
        SaveStep answer = SaveStep::FAILED;
    };
}

#endif // _SAVES_SAVER_H_
