#ifndef _ARCHIVE_RULES_H_
#define _ARCHIVE_RULES_H_

#include <cstdint>
#include <string>

// What the engine can use of the values the game keeps in its code, which liblandstalker reads
// from any byte the code can hold: AssetExporter refuses an archive with anything else, and
// AssetSource one written otherwise, each saying why.
namespace ArchiveRules
{
    // The sound driver's commands, as the game queues them (ProcessSoundQueue; the Cube driver's
    // CubeCommand): music tracks, sound effects, and from $FD the driver's own (fade out, stop, mute)
    constexpr int FIRST_MUSIC = 0x01;
    constexpr int LAST_MUSIC = 0x40;
    constexpr int FIRST_SFX = 0x41;
    constexpr int LAST_SFX = 0x7A;
    constexpr int FIRST_DRIVER_COMMAND = 0xFD;

    // What a room plays (sound/room_music.yaml's tracks and tree_warp_track): a music track or one
    // of the driver's own commands
    constexpr bool IsRoomMusicTrack(int value)
    {
        return (value >= FIRST_MUSIC && value <= LAST_MUSIC) || (value >= FIRST_DRIVER_COMMAND && value <= 0xFF);
    }
    inline std::string RoomMusicTrackRule()
    {
        return "a music track (" + std::to_string(FIRST_MUSIC) + " to " + std::to_string(LAST_MUSIC) +
            ") or a command of the sound driver's (253 fade out, 254 stop, 255 mute)";
    }

    // The item the game holds in an empty equipment slot (g_EquippedSword, g_EquippedArmour), which
    // entities/equipment.yaml's palette item lists must hold: its colours are for nothing worn
    constexpr uint16_t NOTHING_WORN = 0;

    // A flag's name (state/flag_names.yaml): what the engine shows for it and the dump writes,
    // as flags.inc spells them without their FLAG_ prefix
    inline bool IsFlagName(const std::string& name)
    {
        if (name.empty())
        {
            return false;
        }
        for (const char c : name)
        {
            if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'))
            {
                return false;
            }
        }
        return true;
    }
    inline std::string FlagNameRule()
    {
        return "a name of capital letters, digits and underscores";
    }
}

#endif // _ARCHIVE_RULES_H_
