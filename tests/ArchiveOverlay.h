#ifndef _TESTS_ARCHIVE_OVERLAY_H_
#define _TESTS_ARCHIVE_OVERLAY_H_

// An assets archive's files with some of them replaced or taken away, in memory, for the tests that
// check what the engine refuses (the archive itself is the user's: nothing is written to it)

#include "AssetFiles.h"
#include "AssetSource.h"

#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

class ArchiveOverlay : public AssetFiles
{
public:
    // Each change gives a file's new contents, or nullopt to take it away
    using Changes = std::map<std::string, std::optional<std::string>>;

    ArchiveOverlay(const std::filesystem::path& zip, Changes changes)
        : files(zip), changes(std::move(changes))
    {
    }

    std::optional<std::vector<uint8_t>> Read(const std::string& path) const override
    {
        if (const auto change = changes.find(path); change != changes.end())
        {
            if (!change->second)
            {
                return std::nullopt;
            }
            return std::vector<uint8_t>(change->second->begin(), change->second->end());
        }
        return files.Read(path);
    }

    std::string GetName() const override
    {
        return files.GetName();
    }

    // The folder's names as the archive lists them, with the files added there (a subfolder's as
    // "name/") and those taken away left out
    std::optional<std::vector<std::string>> List(const std::string& folder) const override
    {
        std::optional<std::vector<std::string>> listed = files.List(folder);
        std::set<std::string> names;
        if (listed)
        {
            names.insert(listed->begin(), listed->end());
        }
        const std::string prefix = folder.empty() ? std::string() : folder + "/";
        bool added = false;
        for (const auto& [path, contents] : changes)
        {
            if (path.compare(0, prefix.size(), prefix) != 0 || path.size() == prefix.size())
            {
                continue;
            }
            const std::string rest = path.substr(prefix.size());
            const std::size_t slash = rest.find('/');
            if (contents)
            {
                names.insert(slash == std::string::npos ? rest : rest.substr(0, slash + 1));
                added = true;
            }
            else if (slash == std::string::npos)
            {
                names.erase(rest);
            }
        }
        if (!listed && !added)
        {
            return std::nullopt;
        }
        return std::vector<std::string>(names.begin(), names.end());
    }

    // The archive, changed, as the engine opens it
    static std::shared_ptr<const AssetSource> Open(const std::filesystem::path& zip, Changes changes = {})
    {
        return std::make_shared<const AssetSource>(std::make_unique<ArchiveOverlay>(zip, std::move(changes)));
    }

private:
    ZipFiles files;
    Changes changes;
};

// What f throws, or "" if it doesn't
template <class F> std::string Thrown(F f)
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

#endif // _TESTS_ARCHIVE_OVERLAY_H_
