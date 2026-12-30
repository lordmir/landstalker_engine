#ifndef _ROOM_MUSIC_H_
#define _ROOM_MUSIC_H_

// Which music a room's load starts, from the story's flags (LoadRoomMusic, mapload.asm)

#include "RoomGraphics.h"
#include "state/FlagSet.h"

#include <cstdint>
#include <optional>

// A room's track (RoomMusic::tracks for its bgm) as the story has it: nullopt while the rules'
// silent_while_flag is set, when the game starts nothing and g_BGM keeps the track that was playing;
// else the track with the swaps applied in order, each to what the one before left
inline std::optional<uint8_t> SelectRoomMusicTrack(const RoomMusic& music, uint8_t track, const FlagSet& flags)
{
    if (flags.IsSet(music.silent_while_flag))
    {
        return std::nullopt;
    }
    for (const RoomMusic::Swap& swap : music.swaps)
    {
        if (track == swap.track && flags.IsSet(swap.flag))
        {
            track = swap.plays;
        }
    }
    return track;
}

// The same from the room's music index (its bgm): std::out_of_range past the tracks
inline std::optional<uint8_t> SelectRoomMusic(const RoomMusic& music, uint8_t bgm, const FlagSet& flags)
{
    return SelectRoomMusicTrack(music, music.tracks.at(bgm), flags);
}

#endif // _ROOM_MUSIC_H_
