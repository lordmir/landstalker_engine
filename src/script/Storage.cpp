#include "Storage.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <random>
#include <system_error>
#include <thread>

#ifdef _WIN32
#include <io.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace script
{
    namespace
    {
        constexpr std::size_t MAX_SEGMENTS = 8;
        constexpr std::size_t MAX_SEGMENT = 64;
        constexpr std::size_t MAX_STORAGE_NAME = 256;
        constexpr const char* TEMP_FOLDER = ".tmp";
        constexpr std::chrono::hours TEMP_KEPT{24};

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

        // What is at path. If that can't be told it throws: a file that can't be reached mustn't pass
        // for none.
        std::filesystem::file_type TypeOf(const std::filesystem::path& path, std::string_view name)
        {
            std::error_code error;
            const std::filesystem::file_type type = std::filesystem::status(Long(path), error).type();
            if (type == std::filesystem::file_type::none || type == std::filesystem::file_type::unknown)
            {
                Failed("storage", name, error);
            }
            return type;
        }

        // The size of the file at path, or nullopt if it has just gone
        std::optional<uint64_t> SizeOf(const std::filesystem::path& path, std::string_view name)
        {
            std::error_code error;
            const uintmax_t size = std::filesystem::file_size(Long(path), error);
            if (error && error != std::errc::no_such_file_or_directory)
            {
                Failed("storage.size of", name, error);
            }
            return error ? std::nullopt : std::optional<uint64_t>(size);
        }

        // Writes (or appends) data to a file, and if durable on to the disk: the first thing that
        // failed, or none if all of it got there. With a full disk that may only show as the file is
        // flushed, synced or closed.
        std::error_code WriteBytes(const std::filesystem::path& path, std::string_view data, bool append, bool durable)
        {
            const auto failure = [] { return std::error_code(errno ? errno : EIO, std::generic_category()); };
            errno = 0;
#ifdef _WIN32
            std::FILE* const file = _wfopen(path.c_str(), append ? L"ab" : L"wb");
#else
            std::FILE* const file = std::fopen(path.c_str(), append ? "ab" : "wb");
#endif
            if (!file)
            {
                return failure();
            }
            bool done = std::fwrite(data.data(), 1, data.size(), file) == data.size() && std::fflush(file) == 0;
            if (done && durable)
            {
#ifdef _WIN32
                done = _commit(_fileno(file)) == 0;
#else
                done = fsync(fileno(file)) == 0;
#endif
            }
            const std::error_code error = done ? std::error_code() : failure();
            return std::fclose(file) != 0 && done ? failure() : error;
        }

        // Puts a written file in another's place
        void Replace(const std::filesystem::path& from, const std::filesystem::path& to, std::error_code& error)
        {
            std::filesystem::rename(from, to, error);
#ifdef _WIN32
            // Refused while a virus scanner or another running engine has the old one open: soon over
            for (int i = 0; error == std::errc::permission_denied && i < 10; ++i)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                std::filesystem::rename(from, to, error);
            }
#endif
        }

        // Puts a folder's entries (a file made or renamed in it) on the disk. Best effort: the files
        // are in place by then, and not every file system can. Windows has no such call.
        void SyncFolder([[maybe_unused]] const std::filesystem::path& folder)
        {
#ifndef _WIN32
            const int handle = open(folder.c_str(), O_RDONLY | O_CLOEXEC);
            if (handle >= 0)
            {
                fsync(handle);
                close(handle);
            }
#endif
        }

        // 16 random hex digits
        std::string MakeToken()
        {
            std::random_device random;
            char text[17];
            std::snprintf(text, sizeof(text), "%08x%08x", static_cast<unsigned>(random()), static_cast<unsigned>(random()));
            return text;
        }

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

    FileStorage::FileStorage(std::filesystem::path root_in, Limit bytes, Limit files_in, std::function<void()> on_change_in,
                             bool durable_in)
        : Storage(bytes, files_in), root(std::move(root_in)), on_change(std::move(on_change_in)), durable(durable_in),
          token(MakeToken())
    {
        namespace fs = std::filesystem;
        std::error_code error;
        const bool made = fs::create_directories(Long(root), error);
        if (error || !fs::is_directory(Long(root), error))
        {
            throw StorageError("the storage area can't be made: " + (error ? error.message() : std::string("not a folder")));
        }
        root = fs::canonical(Long(root), error);
        if (error)
        {
            Failed("the storage area", "", error);
        }
        if (made && durable)
        {
            for (fs::path folder = root; folder != folder.parent_path(); folder = folder.parent_path())
            {
                SyncFolder(Long(folder.parent_path()));
            }
        }
        // Old leftover temporary files (a write cut short) go: a newer one may be another running
        // engine's. Nothing may be written through a link.
        const fs::path temporaries = root / TEMP_FOLDER;
        const fs::file_type type = fs::symlink_status(Long(temporaries), error).type();
        if (type != fs::file_type::directory && type != fs::file_type::not_found)
        {
            fs::remove(Long(temporaries), error);
        }
        const fs::file_time_type now = fs::file_time_type::clock::now();
        for (fs::directory_iterator it(Long(temporaries), error), end; !error && it != end; it.increment(error))
        {
            std::error_code ignored;
            const fs::file_time_type written = it->last_write_time(ignored);
            if (!ignored && now - written > TEMP_KEPT)
            {
                fs::remove(it->path(), ignored);
            }
        }
        // What the area holds is counted
        Count(root, error);
        if (error)
        {
            throw StorageError("the storage area can't be read: " + error.message());
        }
    }

    void FileStorage::Count(const std::filesystem::path& folder, std::error_code& error)
    {
        namespace fs = std::filesystem;
        for (fs::directory_iterator it(Long(folder), error), end; !error && it != end; it.increment(error))
        {
            std::error_code ignored;
            const fs::file_type type = it->symlink_status(ignored).type();
            if (type == fs::file_type::directory && !(folder == root && it->path().filename() == TEMP_FOLDER))
            {
                Count(it->path(), ignored);
            }
            else if (type == fs::file_type::regular)
            {
                const uintmax_t size = it->file_size(ignored);
                used += ignored ? 0 : size;
                files += ignored ? 0 : 1;
            }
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
        if (TypeOf(path, name) != fs::file_type::regular)
        {
            return std::nullopt;
        }
        return SizeOf(path, name);
    }

    std::optional<std::string> FileStorage::Read(std::string_view name)
    {
        namespace fs = std::filesystem;
        const fs::path path = PathOf(name, false);
        if (TypeOf(path, name) != fs::file_type::regular)
        {
            return std::nullopt;
        }
        // Its whole size, or an error: a read cut short mustn't pass for the file
        std::ifstream in(Long(path), std::ios::binary | std::ios::ate);
        const std::streamoff size = in ? static_cast<std::streamoff>(in.tellg()) : -1;
        std::string data(static_cast<std::size_t>(std::max<std::streamoff>(size, 0)), '\0');
        if (size < 0 || !in.seekg(0) || !in.read(data.data(), size))
        {
            throw StorageError("'" + std::string(name) + "' can't be read");
        }
        return data;
    }

    void FileStorage::Write(std::string_view name, std::string_view data, bool append)
    {
        namespace fs = std::filesystem;
        const fs::path path = PathOf(name, false);
        const fs::file_type type = TypeOf(path, name);
        if (type != fs::file_type::not_found && type != fs::file_type::regular)
        {
            throw StorageError("'" + std::string(name) + (type == fs::file_type::directory ? "' is a folder" : "' isn't a file"));
        }
        // The size on disk before and after, not a name index: on a case-insensitive file system
        // 'A' and 'a' are one file. None: no file (or no longer, another running engine having just
        // removed it).
        const std::optional<uint64_t> old = type == fs::file_type::regular ? SizeOf(path, name) : std::nullopt;
        const uint64_t now = append ? old.value_or(0) + data.size() : data.size();
        CheckLimits(old, now);
        // An append goes to the file itself, a new one's too: another running engine may be making the
        // same file, and each keeps the other's. One that fails is cut off again (with anything the
        // other appended in that moment). The rest goes through a temporary file.
        const fs::path written = append ? path : root / TEMP_FOLDER / (token + "-" + std::to_string(++serial));
        std::error_code error;
        fs::create_directories(Long(written.parent_path()), error);
        if (error)
        {
            Failed(append ? "storage.append to" : "storage.write of", name, error);
        }
        error = WriteBytes(Long(written), data, append, durable);
        if (!error && !append)
        {
            fs::create_directories(Long(path.parent_path()), error);
            if (!error)
            {
                Replace(Long(written), Long(path), error);
            }
        }
        if (error)
        {
            std::error_code ignored;
            if (append && old)
            {
                fs::resize_file(Long(written), *old, ignored);
            }
            else
            {
                fs::remove(Long(written), ignored);
            }
            Failed(append ? "storage.append to" : "storage.write of", name, error);
        }
        if (durable && (!append || !old))
        {
            // The file's folder, and those above it that may be new, up to the area's
            for (fs::path folder = path.parent_path(); folder.native().size() >= root.native().size(); folder = folder.parent_path())
            {
                SyncFolder(Long(folder));
            }
        }
        // Another running engine may have changed the file since it was counted
        const uint64_t size = fs::file_size(Long(path), error);
        used = used - std::min(used, old.value_or(0)) + (error ? now : size);
        files += old ? 0 : 1;
        Changed();
    }

    bool FileStorage::Remove(std::string_view name)
    {
        namespace fs = std::filesystem;
        const fs::path path = PathOf(name, false);
        if (TypeOf(path, name) != fs::file_type::regular)
        {
            return false;
        }
        std::error_code error;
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
        if (TypeOf(path, folder) != fs::file_type::directory)
        {
            return std::nullopt;
        }
        std::error_code error;
        std::vector<std::string> names;
        for (fs::directory_iterator it(Long(path), error), end; !error && it != end; it.increment(error))
        {
            // As UTF-8: a name outside Windows's code page would throw as a string
            const std::u8string text = it->path().filename().u8string();
            const std::string name(text.begin(), text.end());
            if (name.empty() || name.front() == '.')
            {
                continue; // .tmp/, and nothing a script could have named
            }
            std::error_code unknown;
            const fs::file_type type = it->symlink_status(unknown).type();
            if (type == fs::file_type::none || type == fs::file_type::unknown)
            {
                error = unknown;
                break;
            }
            // Not a link, a device, or what another running engine has just removed
            if (type == fs::file_type::directory || type == fs::file_type::regular)
            {
                names.push_back(type == fs::file_type::directory ? name + "/" : name);
            }
        }
        if (error)
        {
            Failed("storage.list of", folder, error);
        }
        std::sort(names.begin(), names.end());
        return names;
    }
}
