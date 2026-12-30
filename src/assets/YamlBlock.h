#ifndef _YAML_BLOCK_H_
#define _YAML_BLOCK_H_

#include <optional>
#include <string>
#include <vector>

// One entry of a YAML file's nested block mappings, path[0]: path[1]: ... path.back(): (the last
// key's line and every line under it, dedented to it), found by the lines' indentation alone,
// without parsing the file: far quicker than a parse, for a value read from many files (each room's
// flags.room_transitions, as the archive opens). Exactly what a YAML parser would read, or nullopt:
// the file must be in the plain form liblandstalker's YAML is, else nullopt (a parse is needed). In
// that form every line is blank, a comment, a "key:" line (a key of letters, digits and _; its value
// on the line, if any, a scalar quoted on the line, or neither a block scalar, an anchor, an alias
// nor a tag, any flow collection in it closed on the line, with no quote in it), a "- " sequence
// entry (alike) or a flow collection alone (the value of the key above, as RoomToYaml writes an
// empty list); the top level is path[0]'s line alone; each mapping on the path is a block one whose
// keys are at one indentation, path's key among them once. Lines end in \n (no \r), indented with spaces. A file that isn't YAML at all
// may be read as if it were: a parse of the whole file says so.
std::optional<std::string> FindYamlBlock(const std::string& text, const std::vector<std::string>& path);

#endif // _YAML_BLOCK_H_
