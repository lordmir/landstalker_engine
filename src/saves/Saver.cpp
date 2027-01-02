#include "Saver.h"

#include <stdexcept>
#include <utility>

namespace saves
{
    FileSaver::FileSaver(std::shared_ptr<const SaveFile> file_in, std::shared_ptr<SaveStore> store_in,
                         std::function<std::string(uint16_t)> place_in, std::function<void(const std::string&)> log_in)
        : file(std::move(file_in)), store(std::move(store_in)), place(std::move(place_in)), log(std::move(log_in))
    {
    }

    void FileSaver::SetSlot(std::optional<int> slot_in, Kept kept_in)
    {
        slot = slot_in;
        kept = std::move(kept_in);
    }

    void FileSaver::Begin(const GameState& state)
    {
        answer = SaveStep::FAILED;
        try
        {
            Save(state);
            answer = SaveStep::SAVED;
        }
        catch (const std::exception& e)
        {
            log(std::string("The game wasn't saved: ") + e.what());
        }
    }

    void FileSaver::Save(const GameState& state)
    {
        if (!slot)
        {
            throw std::runtime_error("no save slot is being played");
        }
        std::string name; // (Only a comment: no reason to lose the save)
        try
        {
            name = place(state.location.room);
        }
        catch (const std::exception& e)
        {
            log(std::string("The saved place's name can't be read: ") + e.what());
        }
        const std::string text = file->Write(state, kept, name);
        const Loaded read = file->Read(text);
        if (!(read.state == file->AsLoaded(state)) || read.kept != kept)
        {
            throw std::runtime_error("its save doesn't read back as the game's state");
        }
        store->Write(*slot, text);
    }
}
