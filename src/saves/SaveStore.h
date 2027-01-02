#ifndef _SAVES_SAVE_STORE_H_
#define _SAVES_SAVE_STORE_H_

#include "script/Storage.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The save slots as files of a storage area, one each (slot001.yaml...), so a damaged file costs one
// save. What a file holds isn't known here: a slot is bytes. Slots are numbered from 1.
namespace saves
{
    // Each call throws script::StorageError if the area can't do it, or for a slot there isn't
    class SaveStore
    {
    public:
        // The most bytes a slot holds: a save is some kB, so a bigger file is no save, and isn't read
        static constexpr std::size_t MAX_BYTES = 1024 * 1024;

        SaveStore(std::shared_ptr<script::Storage> storage, int slots);

        enum class Holds
        {
            NOTHING,
            A_FILE,
            SOMETHING_ELSE, // A folder, a link or what can't be told: can't be read, written or removed
        };
        // What has the slot's name on the disk. Never throws for a slot there is.
        Holds Look(int slot) const;
        // The slots that aren't empty, in order, whatever they hold. Other files in the area, slots
        // past the last included, are left alone and not listed.
        std::vector<int> List() const;
        // The slot's bytes, or nullopt if it's empty. Throws if it holds no save file, or too big a one.
        std::optional<std::string> Read(int slot) const;
        // The slot holds these bytes, or if it throws what it held
        void Write(int slot, std::string_view bytes);
        // to holds from's bytes. An empty from throws: a copy never empties a slot.
        void Copy(int from, int to);
        // Whether there was a file, now gone
        bool Remove(int slot);

    private:
        // The slot's file name
        std::string NameOf(int slot) const;

        std::shared_ptr<script::Storage> storage;
        int slots;
    };
}

#endif // _SAVES_SAVE_STORE_H_
