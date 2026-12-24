// yaml_block_test: FindYamlBlock (src/assets/YamlBlock.h), which finds each room's
// flags.room_transitions by indentation as the archive opens (AssetSource::ReadRoomTransitionTable):
// what it finds is what a parse of the whole file reads, and a file it can't be sure of (flow style,
// block scalars, quotes, anchors, duplicate keys, other top-level keys...) gives nullopt, for the
// parse. Needs no ROM or archive (ArchiveCheck checks every room file of an archive likewise).
#include "Check.h"

#include "YamlBlock.h"

#include <yaml-cpp/yaml.h>

#include <cstdio>
#include <string>
#include <vector>

namespace
{
    const std::vector<std::string> PATH{"Room055", "flags", "room_transitions"};

    // A room file as RoomToYaml writes one, with flags.room_transitions as given
    std::string Room(const std::string& transitions, const std::string& before = "", const std::string& after = "")
    {
        return "Room055:\n"
               "  index: 55\n"
               "  display_name: Mercator Castle/1F/Entrance Hall/055 Ver1 (First Visit)\n"
               "  fall_destination: none  # <NONE>\n"
               "  entities:\n"
               "    - type: 22  # Crate\n"
               "      position: {x: 35.5, y: 32.5, z: 0}\n"
               "      flags:\n"
               "        room_transitions: 1\n"
               "  warps:\n"
               "    []\n" +
               before +
               "  flags:\n"
               "    entity_hides:\n"
               "      - {flag: 3, entity: 1}\n" +
               transitions +
               "    tileswaps:\n"
               "      []\n" +
               after;
    }

    // What a parse of the whole file reads there, as YAML text; "" if it reads nothing
    std::string Parsed(const std::string& text)
    {
        const YAML::Node node = YAML::Load(text)["Room055"]["flags"]["room_transitions"];
        return node ? YAML::Dump(node) : std::string();
    }

    void CheckSame(const std::string& text, const char* what)
    {
        const auto block = FindYamlBlock(text, PATH);
        CHECK_MSG(block.has_value(), std::string(what) + ": found");
        if (block)
        {
            const YAML::Node node = YAML::Load(*block)["room_transitions"];
            CHECK_MSG(node && YAML::Dump(node) == Parsed(text), std::string(what) + ": read as a parse reads it");
        }
    }

    void CheckUnsure(const std::string& text, const char* what)
    {
        CHECK_MSG(!FindYamlBlock(text, PATH), std::string(what) + ": left to a parse");
    }
}

int main()
{
    const std::string entries = "    room_transitions:\n"
                                "      - {flag: 145, on_flag_set: true, destination: Room056, order: 26}  # Index 56 (Mercator's)\n"
                                "      - {flag: 191, on_flag_set: true, destination: Room057, order: 28}\n";
    CheckSame(Room(entries), "entries");
    CHECK(FindYamlBlock(Room(entries), PATH) ==
          std::optional<std::string>("room_transitions:\n"
                                     "  - {flag: 145, on_flag_set: true, destination: Room056, order: 26}  # Index 56 (Mercator's)\n"
                                     "  - {flag: 191, on_flag_set: true, destination: Room057, order: 28}\n"));
    CheckSame(Room("    room_transitions:\n      []\n"), "none, as RoomToYaml writes it");
    CheckSame(Room("    room_transitions: []\n"), "none, on the key's line");
    CheckSame(Room("    room_transitions:\n"), "a null");
    CheckSame(Room("    room_transitions:\n# a comment\n\n      - {flag: 1, on_flag_set: true, destination: Room001, order: 3}\n"),
              "a comment and a blank line within it");
    CheckSame(Room("    room_transitions:\n      - flag: 1\n        on_flag_set: true\n        destination: Room001\n        order: 3\n"),
              "an entry in block style");
    CheckSame(Room(entries) + "# the end\n", "a comment after it all");
    CheckSame("# A comment\n" + Room(entries), "a comment before it all");
    CheckSame(Room(entries, "  name: Mir's Tower \"top\"  # its 'name'\n"), "quotes within a plain scalar");

    // Not sure: a parse decides
    CheckUnsure(Room(""), "no room_transitions");
    CheckUnsure(Room(entries + entries), "room_transitions twice");
    CheckUnsure(Room(entries, "  flags:\n    room_transitions: []\n"), "flags twice");
    CheckUnsure(Room(entries) + "Room056:\n  index: 56\n", "another top-level key");
    CheckSame(Room(entries, "  name: \"Room055: the flags \\\" # & | [\"  # a comment\n  other: 'it''s # here'\n"),
              "quoted values on their lines");
    CheckUnsure(Room(entries, "  name: \"Room055: the flags\n    \"\n"), "a quoted value over two lines");
    CheckUnsure(Room(entries, "  name: 'it''s\n    '\n"), "a single-quoted value over two lines");
    CheckUnsure(Room(entries, "  name: \"a\" b\n"), "a quoted value with more after it");
    CheckUnsure(Room(entries, "  pair: {a: \"x # y\"}\n"), "a quote in a flow mapping");
    CheckUnsure(Room("    room_transitions:\n      - {flag: 1, destination: \"Room001\"}\n"), "a quote in an entry");
    CheckUnsure(Room(entries, "  notes: |\n    flags:\n      room_transitions: []\n"), "a block scalar");
    CheckUnsure(Room(entries, "  notes: >\n    text\n"), "a folded block scalar");
    CheckUnsure(Room(entries, "  base: &base {a: 1}\n"), "an anchor");
    CheckUnsure(Room(entries, "  copy: *base\n"), "an alias");
    CheckUnsure(Room(entries, "  tagged: !!str 5\n"), "a tag");
    CheckUnsure(Room(entries, "  wrapped: {a: 1,\n    b: 2}\n"), "a flow mapping over two lines");
    CheckUnsure(Room(entries, "  name: one\n    two\n"), "a plain scalar over two lines");
    CheckUnsure(Room("    room_transitions:\n    - {flag: 1, on_flag_set: true, destination: Room001, order: 3}\n"),
                "a sequence at its key's indentation");
    CheckUnsure("Room055: {flags: {room_transitions: []}}\n", "flow style");
    CheckUnsure("Room055:\n  flags: {room_transitions: []}\n", "flags in flow style");
    CheckUnsure("---\n" + Room(entries), "a document marker");
    std::string crlf = Room(entries);
    for (std::size_t at = crlf.find('\n'); at != std::string::npos; at = crlf.find('\n', at + 2))
    {
        crlf.insert(at, "\r");
    }
    CheckUnsure(crlf, "CR LF line ends");
    CheckUnsure("Room055:\n\t flags:\n", "a tab");
    CheckUnsure("Room056:\n  flags:\n    room_transitions: []\n", "another room");
    CheckUnsure("", "nothing");

    std::printf("%d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
