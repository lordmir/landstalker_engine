#include "SaveStore.h"

#include <algorithm>
#include <cstdio>

namespace saves
{
    SaveStore::SaveStore(std::shared_ptr<script::Storage> storage_in, int slots_in)
        : storage(std::move(storage_in)), slots(slots_in)
    {
    }

    std::vector<int> SaveStore::List() const
    {
        const std::vector<std::string> names = storage->List("").value_or(std::vector<std::string>{}); // Sorted
        std::vector<int> used;
        for (int slot = 1; slot <= slots; ++slot)
        {
            if (std::binary_search(names.begin(), names.end(), NameOf(slot)) || Look(slot) != Holds::NOTHING)
            {
                used.push_back(slot);
            }
        }
        return used;
    }

    SaveStore::Holds SaveStore::Look(int slot) const
    {
        // Asked by name: a link isn't listed, and where case doesn't count SLOT001.YAML is slot 1's file
        const std::string name = NameOf(slot);
        try
        {
            return storage->Size(name) ? Holds::A_FILE : storage->List(name) ? Holds::SOMETHING_ELSE : Holds::NOTHING;
        }
        catch (const script::StorageError&)
        {
            return Holds::SOMETHING_ELSE;
        }
    }

    std::optional<std::string> SaveStore::Read(int slot) const
    {
        const std::string name = NameOf(slot);
        const std::optional<std::size_t> size = storage->Size(name);
        if (!size && storage->List(name))
        {
            throw script::StorageError("save slot " + std::to_string(slot) + " is a folder");
        }
        if (size.value_or(0) > MAX_BYTES)
        {
            throw script::StorageError("save slot " + std::to_string(slot) + " is too big to be a save (" + std::to_string(*size) + " bytes)");
        }
        return storage->Read(name);
    }

    void SaveStore::Write(int slot, std::string_view bytes)
    {
        const std::string name = NameOf(slot);
        if (bytes.size() > MAX_BYTES)
        {
            throw script::StorageError("a save of " + std::to_string(bytes.size()) + " bytes is too big");
        }
        storage->Write(name, bytes, false);
    }

    void SaveStore::Copy(int from, int to)
    {
        const std::optional<std::string> bytes = Read(from);
        if (!bytes)
        {
            throw script::StorageError("save slot " + std::to_string(from) + " is empty");
        }
        Write(to, *bytes);
    }

    bool SaveStore::Remove(int slot)
    {
        return storage->Remove(NameOf(slot));
    }

    std::string SaveStore::NameOf(int slot) const
    {
        if (slot < 1 || slot > slots)
        {
            throw script::StorageError("there is no save slot " + std::to_string(slot));
        }
        char name[32];
        std::snprintf(name, sizeof(name), "slot%03d.yaml", slot);
        return name;
    }
}
