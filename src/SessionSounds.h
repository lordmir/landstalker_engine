#ifndef _SESSION_SOUNDS_H_
#define _SESSION_SOUNDS_H_

#include "RoomSession.h"
#include "SoundQueue.h"

// The sounds a tick of the session started (an Enter's too), into the game's sound queue as trap #0
// words, whatever they are (effects, music, the driver's commands: the queue sorts them), in the
// order the game's code queues them: Events::sounds (the player's, the scripts', the conditions',
// Lua's, items'), each of action_sounds (cutscenes, dialogue, chests) at its place among them
// (action_sounds_at), and the room's music (Events::music) at its own (music_at). main.cpp's frames
// and the scenario harness's both queue this way.
void QueueSessionSounds(const RoomSession::Events& events, SoundQueue& queue);

// The words Friday's animation sent at the end of the session's last frame (friday::Frame::sounds),
// after the frame's own
void QueueFridaySounds(const friday::Frame& frame, SoundQueue& queue);

#endif // _SESSION_SOUNDS_H_
