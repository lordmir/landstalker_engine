#include "Storage.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <system_error>

namespace script
{
    namespace
    {
        constexpr std::size_t MAX_SEGMENTS = 8;
        constexpr std::size_t MAX_SEGMENT = 64;
        constexpr std::size_t MAX_STORAGE_NAME = 256;
        constexpr const char* TEMP_FOLDER = ".tmp";

        bool NameChar(char c)
        {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' ||
                   c == '-';
        }

        // A Windows device name, whatever its case and extension: CON, PRN, AUX, NUL, COM0-9, LPT0-9
        bool DeviceName(std::string_view segment)
        {
            const std::string_view stem = segment.substr(0, segment.find('.'));
            std::string upper;
            for (const char c : stem)
            {
                upper += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            }
            if (upper == "CON" || upper == "PRN" || upper == "AUX" || upper == "NUL")
            {
                return true;
            }
            return upper.size() == 4 && (upper.starts_with("COM") || upper.starts_with("LPT")) && upper[3] >= '0' &&
                   upper[3] <= '9';
        }

        std::string LimitText(Limit limit)
        {
            return limit ? std::to_string(*limit) : std::string("unlimited");
        }

        // A filesystem error as a message naming the storage name only (a native path names the
        // user's home folder)
        [[noreturn]] void Failed(const char* what, std::string_view name, const std::error_code& error)
        {
            throw StorageError(std::string(what) + " '" + std::string(name) + "': " + error.message());
        }

#ifdef _WIN32
        // Long paths: the area's path plus a 256-byte name can pass MAX_PATH
        std::filesystem::path Long(const std::filesystem::path& path)
        {
            const std::wstring text = path.wstring();
            if (text.starts_with(L"\\\\?\\") || !path.is_absolute())
            {
                return path;
            }
            return std::filesystem::path(L"\\\\?\\" + text);
        }
#else
        const std::filesystem::path& Long(const std::filesystem::path& path)
        {
            return path;
        }
#endif

        std::vector<std::string> SplitName(std::string_view name)
        {
            std::vector<std::string> parts;
            std::size_t start = 0;
            while (start <= name.size())
            {
                const std::size_t slash = name.find('/', start);
                parts.emplace_back(name.substr(start, slash == std::string_view::npos ? std::string_view::npos : slash - start));
                if (slash == std::string_view::npos)
                {
                    break;
                }
                start = slash + 1;
            }
            return parts;
        }
    }

    std::string StorageNameProblem(std::string_view name, bool folder)
    {
        if (folder && name.empty())
        {
            return {};
        }
        if (name.empty())
        {
            return "is empty";
        }
        if (name.size() > MAX_STORAGE_NAME)
        {
            return "is longer than " + std::to_string(MAX_STORAGE_NAME) + " bytes";
        }
        const std::vector<std::string> parts = SplitName(name);
        if (parts.size() > MAX_SEGMENTS)
        {
            return "has more than " + std::to_string(MAX_SEGMENTS) + " parts";
        }
        for (const std::string& part : parts)
        {
            if (part.empty())
            {
                return "has an empty part (a leading, trailing or doubled '/')";
            }
            if (part.size() > MAX_SEGMENT)
            {
                return "has a part longer than " + std::to_string(MAX_SEGMENT) + " bytes";
            }
            if (!std::all_of(part.begin(), part.end(), NameChar))
            {
                return "has a character other than A-Z, a-z, 0-9, '_', '.' and '-'";
            }
            if (part.front() == '.')
            {
                return "has a part starting with '.'";
            }
            if (part.back() == '.')
            {
                return "has a part ending with '.'";
            }
            if (DeviceName(part))
            {
                return "has a part that is a device's name on Windows (" + part + ")";
            }
        }
        return {};
    }

    void Storage::CheckLimits(std::optional<uint64_t> old, uint64_t now) const
    {
        const uint64_t used = Used();
        const uint64_t after = used - old.value_or(0) + now;
        if (bytes_limit && now > old.value_or(0) && after > *bytes_limit)
        {
            throw StorageError("storage is full (lua.yaml limits.storage, " + LimitText(bytes_limit) + " bytes; " +
                               std::to_string(used) + " used)");
        }
        if (files_limit && !old && Files() + 1 > *files_limit)
        {
            throw StorageError("storage is full (lua.yaml limits.storage, " + LimitText(files_limit) + " files)");
        }
    }

    std::optional<std::size_t> MemoryStorage::Size(std::string_view name)
    {
        const auto found = files.find(name);
        return found == files.end() ? std::nullopt : std::optional<std::size_t>(found->second.size());
    }

    std::optional<std::string> MemoryStorage::Read(std::string_view name)
    {
        const auto found = files.find(name);
        return found == files.end() ? std::nullopt : std::optional<std::string>(found->second);
    }

    void MemoryStorage::Write(std::string_view name, std::string_view data, bool append)
    {
        const auto found = files.find(name);
        const std::optional<uint64_t> old = found == files.end() ? std::nullopt : std::optional<uint64_t>(found->second.size());
        const uint64_t now = append ? old.value_or(0) + data.size() : data.size();
        // A file and a folder of one name can't both be
        const std::string as_folder = std::string(name) + "/";
        const auto inside = files.lower_bound(as_folder);
        if (inside != files.end() && inside->first.starts_with(as_folder))
        {
            throw StorageError("'" + std::string(name) + "' is a folder");
        }
        for (std::size_t slash = name.find('/'); slash != std::string_view::npos; slash = name.find('/', slash + 1))
        {
            if (files.count(name.substr(0, slash)))
            {
                throw StorageError("'" + std::string(name.substr(0, slash)) + "' is a file, not a folder");
            }
        }
        CheckLimits(old, now);
        std::string& file = files[std::string(name)];
        if (append)
        {
            file.append(data);
        }
        else
        {
            file.assign(data);
        }
        used = used - old.value_or(0) + now;
    }

    bool MemoryStorage::Remove(std::string_view name)
    {
        const auto found = files.find(name);
        if (found == files.end())
        {
            return false;
        }
        used -= found->second.size();
        files.erase(found);
        return true;
    }

    std::optional<std::vector<std::string>> MemoryStorage::List(std::string_view folder)
    {
        const std::string prefix = folder.empty() ? std::string() : std::string(folder) + "/";
        std::vector<std::string> names;
        bool exists = folder.empty();
        for (auto it = files.lower_bound(prefix); it != files.end() && it->first.starts_with(prefix); ++it)
        {
            exists = true;
            const std::string rest = it->first.substr(prefix.size());
            const std::size_t slash = rest.find('/');
            std::string entry = slash == std::string::npos ? rest : rest.substr(0, slash + 1);
            if (names.empty() || names.back() != entry)
            {
                names.push_back(std::move(entry));
            }
        }
        if (!exists)
        {
            return std::nullopt;
        }
        std::sort(names.begin(), names.end());
        names.erase(std::unique(names.begin(), names.end()), names.end());
        return names;
    }

    FileStorage::FileStorage(std::filesystem::path root_in, Limit bytes, Limit files_in, std::function<void()> on_change_in)
        : Storage(bytes, files_in), root(std::move(root_in)), on_change(std::move(on_change_in))
    {
        namespace fs = std::filesystem;
        std::error_code error;
        fs::create_directories(Long(root), error);
        if (error || !fs::is_directory(Long(root), error))
        {
            throw StorageError("the storage area can't be made: " + (error ? error.message() : std::string("not a folder")));
        }
        root = fs::canonical(Long(root), error);
        if (error)
        {
            Failed("the storage area", "", error);
        }
        // Leftover temporary files (a write cut short) go; then what the area holds is counted
        fs::remove_all(Long(root / TEMP_FOLDER), error);
        for (fs::recursive_directory_iterator it(Long(root), fs::directory_options::none, error), end; !error && it != end;
             it.increment(error))
        {
            const fs::file_status status = it->symlink_status(error);
            if (error)
            {
                break;
            }
            if (fs::is_symlink(status))
            {
                it.disable_recursion_pending();
                continue;
            }
            if (fs::is_regular_file(status))
            {
                const uintmax_t size = it->file_size(error);
                if (!error)
                {
                    used += size;
                    ++files;
                }
                error.clear();
            }
        }
        if (error)
        {
            throw StorageError("the storage area can't be read: " + error.message());
        }
    }

    std::filesystem::path FileStorage::PathOf(std::string_view name, bool folder) const
    {
        namespace fs = std::filesystem;
        if (const std::string problem = StorageNameProblem(name, folder); !problem.empty())
        {
            throw StorageError("'" + std::string(name) + "' " + problem);
        }
        fs::path path = root;
        std::error_code error;
        for (const std::string& part : name.empty() ? std::vector<std::string>{} : SplitName(name))
        {
            path /= part;
            const fs::file_status status = fs::symlink_status(Long(path), error);
            if (fs::is_symlink(status))
            {
                throw StorageError("'" + std::string(name) + "' passes through a symbolic link");
            }
        }
        const fs::path resolved = fs::weakly_canonical(Long(path), error);
        if (error)
        {
            Failed("storage", name, error);
        }
        const auto [mismatch, unused] = std::mismatch(root.begin(), root.end(), resolved.begin(), resolved.end());
        if (mismatch != root.end())
        {
            throw StorageError("'" + std::string(name) + "' leaves the storage area");
        }
        return path;
    }

    void FileStorage::Changed()
    {
        if (on_change)
        {
            on_change();
        }
    }

    std::optional<std::size_t> FileStorage::Size(std::string_view name)
    {
        namespace fs = std::filesystem;
        const fs::path path = PathOf(name, false);
        std::error_code error;
        if (!fs::is_regular_file(Long(path), error))
        {
            return std::nullopt;
        }
        const uintmax_t size = fs::file_size(Long(path), error);
        if (error)
        {
            Failed("storage.size of", name, error);
        }
        return static_cast<std::size_t>(size);
    }

    std::optional<std::string> FileStorage::Read(std::string_view name)
    {
        namespace fs = std::filesystem;
        const fs::path path = PathOf(name, false);
        std::error_code error;
        if (!fs::is_regular_file(Long(path), error))
        {
            return std::nullopt;
        }
        std::ifstream in(Long(path), std::ios::binary);
        if (!in)
        {
            throw StorageError("'" + std::string(name) + "' can't be read");
        }
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }

    void FileStorage::Write(std::string_view name, std::string_view data, bool append)
    {
        namespace fs = std::filesystem;
        const fs::path path = PathOf(name, false);
        std::error_code error;
        const bool existed = fs::exists(Long(path), error);
        if (existed && !fs::is_regular_file(Long(path), error))
        {
            throw StorageError("'" + std::string(name) + "' is a folder");
        }
        // The size on disk before and after, not a name index: on a case-insensitive file system
        // 'A' and 'a' are one file
        const std::optional<uint64_t> old = existed ? std::optional<uint64_t>(fs::file_size(Long(path), error)) : std::nullopt;
        const uint64_t now = append ? old.value_or(0) + data.size() : data.size();
        CheckLimits(old, now);
        fs::create_directories(Long(path.parent_path()), error);
        if (error)
        {
            Failed("storage.write of", name, error);
        }
        if (append)
        {
            std::ofstream out(Long(path), std::ios::binary | std::ios::app);
            out.write(data.data(), static_cast<std::streamsize>(data.size()));
            if (!out)
            {
                throw StorageError("'" + std::string(name) + "' can't be written (the disk may be full)");
            }
        }
        else
        {
            fs::create_directories(Long(root / TEMP_FOLDER), error);
            const fs::path temporary = root / TEMP_FOLDER / std::to_string(++serial);
            {
                std::ofstream out(Long(temporary), std::ios::binary | std::ios::trunc);
                out.write(data.data(), static_cast<std::streamsize>(data.size()));
                if (!out)
                {
                    out.close();
                    fs::remove(Long(temporary), error);
                    throw StorageError("'" + std::string(name) + "' can't be written (the disk may be full)");
                }
            }
            fs::rename(Long(temporary), Long(path), error);
            if (error)
            {
                std::error_code ignored;
                fs::remove(Long(temporary), ignored);
                Failed("storage.write of", name, error);
            }
        }
        const uint64_t size = fs::file_size(Long(path), error);
        used = used - old.value_or(0) + (error ? now : size);
        files += existed ? 0 : 1;
        Changed();
    }

    bool FileStorage::Remove(std::string_view name)
    {
        namespace fs = std::filesystem;
        const fs::path path = PathOf(name, false);
        std::error_code error;
        if (!fs::is_regular_file(Long(path), error))
        {
            return false;
        }
        const uintmax_t size = fs::file_size(Long(path), error);
        if (!fs::remove(Long(path), error) || error)
        {
            if (error)
            {
                Failed("storage.remove of", name, error);
            }
            return false;
        }
        used -= std::min<uint64_t>(used, size);
        files -= files ? 1 : 0;
        // The folders it leaves empty go too, up to the area's top: a loop of writes and removes of
        // new names would otherwise leave folders without bound, outside limits.storage
        for (fs::path folder = path.parent_path(); folder.native().size() > root.native().size(); folder = folder.parent_path())
        {
            std::error_code ignored;
            if (!fs::remove(Long(folder), ignored))
            {
                break; // not empty
            }
        }
        Changed();
        return true;
    }

    std::optional<std::vector<std::string>> FileStorage::List(std::string_view folder)
    {
        namespace fs = std::filesystem;
        const fs::path path = PathOf(folder, true);
        std::error_code error;
        if (!fs::is_directory(Long(path), error))
        {
            return std::nullopt;
        }
        std::vector<std::string> names;
        for (fs::directory_iterator it(Long(path), error), end; !error && it != end; it.increment(error))
        {
            const std::string name = it->path().filename().string();
            if (name.empty() || name.front() == '.')
            {
                continue; // .tmp/, and nothing a script could have named
            }
            const fs::file_status status = it->symlink_status(error);
            if (fs::is_symlink(status))
            {
                continue;
            }
            names.push_back(fs::is_directory(status) ? name + "/" : name);
        }
        if (error)
        {
            Failed("storage.list of", folder, error);
        }
        std::sort(names.begin(), names.end());
        return names;
    }
}
