#include "YamlBlock.h"

#include <algorithm>
#include <cstddef>
#include <string_view>

namespace
{
    struct Line
    {
        enum class Kind
        {
            NONE,  // Blank, or a comment alone
            KEY,   // key: value
            ENTRY, // - value
            VALUE, // A flow collection alone, its key's value (key:\n  [])
        };
        Kind kind = Kind::NONE;
        std::size_t indent = 0;
        std::string_view key;
        bool has_value = false; // Something after the key's colon (not a comment)
        std::string_view text;  // The whole line
    };

    std::string_view Trim(std::string_view s)
    {
        while (!s.empty() && s.front() == ' ')
        {
            s.remove_prefix(1);
        }
        while (!s.empty() && s.back() == ' ')
        {
            s.remove_suffix(1);
        }
        return s;
    }

    bool IsKeyChar(char c)
    {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
    }

    // A value as the plain form has it (after a key's colon, an entry's dash, or alone), with any
    // comment after it: nothing; a scalar quoted on the line (" with its \ escapes, ' with its ''),
    // then nothing but a comment; or one not quoted, up to a comment (" #"): neither a block scalar
    // (| >), an anchor (&), an alias (*), a tag (!), a directive or reserved indicator (% @ `) nor a
    // complex key (?), and any flow collection in it closed on the line, its brackets matching, with
    // no quote in it (whose text could hold brackets or a " #"). has_value: anything but a comment.
    bool IsPlainValue(std::string_view value, bool& has_value)
    {
        value = Trim(value);
        has_value = !value.empty() && value.front() != '#';
        if (!has_value)
        {
            return true;
        }
        const char quote = value.front();
        if (quote == '"' || quote == '\'')
        {
            std::size_t i = 1;
            for (; i < value.size(); ++i)
            {
                if (quote == '"' && value[i] == '\\')
                {
                    ++i;
                }
                else if (value[i] == quote)
                {
                    if (quote == '\'' && i + 1 < value.size() && value[i + 1] == '\'')
                    {
                        ++i;
                        continue;
                    }
                    break;
                }
            }
            if (i >= value.size())
            {
                return false;
            }
            const std::string_view after = Trim(value.substr(i + 1));
            return after.empty() || (after.front() == '#' && value[i + 1] == ' ');
        }
        const std::string_view body = Trim(value.substr(0, value.find(" #")));
        if (std::string_view("|>&*!%@`?").find(body.front()) != std::string_view::npos)
        {
            return false;
        }
        if (body.find_first_of("[]{}") == std::string_view::npos)
        {
            return true;
        }
        if (body.find_first_of("\"'") != std::string_view::npos)
        {
            return false;
        }
        std::string open;
        for (const char c : body)
        {
            if (c == '{' || c == '[')
            {
                open.push_back(c == '{' ? '}' : ']');
            }
            else if (c == '}' || c == ']')
            {
                if (open.empty() || open.back() != c)
                {
                    return false;
                }
                open.pop_back();
            }
        }
        return open.empty();
    }

    // "key:" (then a space, or the line's end) and the rest of the line, or false
    bool SplitKey(std::string_view body, std::string_view& key, std::string_view& value)
    {
        std::size_t n = 0;
        while (n < body.size() && IsKeyChar(body[n]))
        {
            ++n;
        }
        if (n == 0 || n >= body.size() || body[n] != ':' || (n + 1 < body.size() && body[n + 1] != ' '))
        {
            return false;
        }
        key = body.substr(0, n);
        value = body.substr(n + 1);
        return true;
    }

    // The line as the plain form has it, or false
    bool Classify(std::string_view text, Line& line)
    {
        line.text = text;
        std::size_t indent = 0;
        while (indent < text.size() && text[indent] == ' ')
        {
            ++indent;
        }
        line.indent = indent;
        const std::string_view content = text.substr(indent);
        if (content.empty() || content.front() == '#')
        {
            line.kind = Line::Kind::NONE;
            return true;
        }
        if (content.front() == '\t' || content.find('\r') != std::string_view::npos)
        {
            return false;
        }
        std::string_view key;
        std::string_view value;
        bool has_value = false;
        if (content == "-" || content.substr(0, 2) == "- ")
        {
            // An entry: a mapping's first key, or a value
            line.kind = Line::Kind::ENTRY;
            const std::string_view rest = Trim(content.substr(1));
            return SplitKey(rest, key, value) ? IsPlainValue(value, has_value) : IsPlainValue(rest, has_value);
        }
        if (content.front() == '[' || content.front() == '{')
        {
            line.kind = Line::Kind::VALUE;
            return IsPlainValue(content, has_value);
        }
        if (!SplitKey(content, key, value) || !IsPlainValue(value, has_value))
        {
            return false;
        }
        line.kind = Line::Kind::KEY;
        line.key = key;
        line.has_value = has_value;
        return true;
    }

    // The first content line from begin on whose indentation is at most indent (the end of a block
    // whose key is at indent), or lines.size()
    std::size_t BlockEnd(const std::vector<Line>& lines, std::size_t begin, std::size_t indent)
    {
        for (std::size_t i = begin; i < lines.size(); ++i)
        {
            if (lines[i].kind != Line::Kind::NONE && lines[i].indent <= indent)
            {
                return i;
            }
        }
        return lines.size();
    }
}

std::optional<std::string> FindYamlBlock(const std::string& text, const std::vector<std::string>& path)
{
    if (path.empty())
    {
        return std::nullopt;
    }
    std::vector<Line> lines;
    const std::string_view all(text);
    for (std::size_t pos = 0; pos <= all.size();)
    {
        const std::size_t end = std::min(all.find('\n', pos), all.size());
        Line line;
        if (!Classify(all.substr(pos, end - pos), line))
        {
            return std::nullopt;
        }
        lines.push_back(line);
        pos = end + 1;
    }
    // The block holding the keys searched: the whole file, then under each key of the path
    std::size_t begin = 0;
    std::size_t end = lines.size();
    std::optional<std::size_t> parent_indent;
    std::size_t found = 0;
    for (std::size_t level = 0; level < path.size(); ++level)
    {
        // Its keys' indentation: the first content line's; every content line at it a key (a
        // sequence there isn't a mapping), none less indented (not YAML)
        std::optional<std::size_t> indent;
        std::optional<std::size_t> at;
        for (std::size_t i = begin; i < end; ++i)
        {
            const Line& line = lines[i];
            if (line.kind == Line::Kind::NONE)
            {
                continue;
            }
            if (!indent)
            {
                indent = line.indent;
                if (parent_indent && *indent <= *parent_indent)
                {
                    return std::nullopt;
                }
            }
            if (line.indent < *indent)
            {
                return std::nullopt;
            }
            if (line.indent > *indent)
            {
                continue;
            }
            if (line.kind != Line::Kind::KEY)
            {
                return std::nullopt;
            }
            if (line.key == path[level])
            {
                if (at)
                {
                    return std::nullopt; // Twice: as a parse reads it, then
                }
                at = i;
            }
            else if (level == 0)
            {
                return std::nullopt; // The top level is path[0] alone
            }
        }
        if (!at)
        {
            return std::nullopt;
        }
        // A mapping on the way, its keys in a block under it
        if (level + 1 < path.size() && lines[*at].has_value)
        {
            return std::nullopt;
        }
        found = *at;
        parent_indent = indent;
        begin = *at + 1;
        end = BlockEnd(lines, begin, *indent);
    }
    // The key's line and those under it, dedented to it
    std::string block;
    for (std::size_t i = found; i < end; ++i)
    {
        const std::string_view line = lines[i].text;
        if (line.size() > *parent_indent && lines[i].indent >= *parent_indent)
        {
            block.append(line.substr(*parent_indent));
        }
        block.push_back('\n');
    }
    return block;
}
