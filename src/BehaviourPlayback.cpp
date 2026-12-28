#include "BehaviourContext.h"
#include "ControllerPlayback.h"
#include "PlayerControl.h"

#include <string>

// The behaviour commands that reach the player's controller playback (PlaybackInput, ResetPlayback,
// LockPlayerInput: spritebehaviours.asm:1715-1731) and their facing (RotatePlayer: :1919-1932),
// through the session (EntityBehaviours::Session's playback and player). Each runs the next command
// in the same tick. What they write outside the entity's sprite (the playback, Player_Action, the
// player's body, facing and pose, the sprites' dirty bits) is kept in the tick's journal, undone with
// a tick that loops (LOOP_VISITS). With no playback or player in the session, the script stops there
// (Stop::UNSUPPORTED), logged once per command.

namespace
{
    using namespace behaviour;
    using Owner = ControllerPlayback::Owner;

    // The command stops the script: what it needs isn't in the session
    Flow Missing(Context& c, const std::string& what)
    {
        c.state.stopped = BehaviourState::Stop::UNSUPPORTED;
        c.Log(c.program.Describe(c.state.ptr) + " needs " + what + ", which this session hasn't: each entity's script stops "
                  "there (first: " + c.Name() + ")",
              "playback " + std::to_string(c.state.cmd));
        return Flow::END_TICK;
    }

    // The entity as the playback's owner: its slot, the script holding the record it runs, the room
    Owner Self(Context& c)
    {
        const auto where = c.program.Locate(c.state.ptr);
        return Owner{Owner::Kind::BEHAVIOUR, c.self - 1, where ? static_cast<int>(where->script) : -1,
                     c.GetSession().room_serial};
    }

    // $34 EB_PlaybackInput (SB:1716-1719): PlaybackInput(BehavParam), whose ext.w d0 makes a param
    // of $80 or more play sequence 0 (subq.w #1; bmi: no seek). One past the table, where the game
    // reads past it, is refused, logged (ControllerPlayback::Start). Then on by 2, the next command
    // this tick (ProcessNextCmdImmediately_2).
    Flow PlaybackInput(Context& c)
    {
        ControllerPlayback* playback = c.GetSession().playback;
        if (!playback)
        {
            return Missing(c, "the controller playback");
        }
        const uint8_t param = c.state.param;
        c.Journal().Playback(*playback);
        playback->Start(param >= 0x80 ? 0 : param, Self(c));
        return Next(c, 2);
    }

    // $35 EB_ResetPlayback (SB:1722-1724): clr.w g_ControllerPlayback, the offset kept; on by 1
    Flow ResetPlayback(Context& c)
    {
        ControllerPlayback* playback = c.GetSession().playback;
        if (!playback)
        {
            return Missing(c, "the controller playback");
        }
        c.Journal().Playback(*playback);
        playback->Stop(Self(c));
        return Next(c, 1);
    }

    // $37 EB_LockPlayerInput (SB:1727-1731): PlaybackInput of the lock's sequence (uses.lock: the
    // code's move.b #$09,d0), then clr.w Player_Action: the whole word, climbing too, the player's
    // own and their body's (a condition read in the same tick sees it); on by 1
    Flow LockPlayerInput(Context& c)
    {
        ControllerPlayback* playback = c.GetSession().playback;
        PlayerControl* player = c.GetSession().player;
        if (!playback || !playback->GetRules() || !player)
        {
            return Missing(c, "the controller playback and the player");
        }
        c.Journal().Playback(*playback);
        playback->Start(playback->GetRules()->lock, Self(c));
        c.Journal().U16(player->Action());
        c.Journal().Body(c.bodies, 0);
        player->Action() = 0;
        c.bodies[0].action = 0;
        return Next(c, 1);
    }

    // $50 EB_RotatePlayer (SB:1921-1932): BehavParam << 6 (lsl.b: its low two bits) as the player's
    // facing, their idle pose for it (SetPlayerIdlePose), AC_FRAME_DIRTY, then LoadSprites; on by 2
    Flow RotatePlayer(Context& c)
    {
        PlayerControl* player = c.GetSession().player;
        if (!player)
        {
            return Missing(c, "the player");
        }
        const uint8_t facing = static_cast<uint8_t>(c.state.param & 3);
        c.Journal().Undo(player, player->SaveRotation());
        c.Journal().Body(c.bodies, 0);
        player->Rotate(facing);
        c.bodies[0].facing = static_cast<uint8_t>(facing << 6);
        // (Drawn now: a cutscene or text this tick shows the player turned, its frame stopped
        // before :46's LoadSprites)
        LoadSprites(c);
        return Next(c, 2);
    }
}

namespace behaviour
{
    void LoadSprites(Context& c)
    {
        // ProjectAllSprites (spriterender.asm:96-118) visits the player and every sprite to the end
        // of the list: _offScreen (:177-186) clears RF_LAYOUT_DIRTY and lists one that had it, else
        // clears AC_FRAME_DIRTY; LoadSpriteFrames (:189-201) clears both on each listed (:338-344)
        // but one SF_HIDDEN. So every RF_LAYOUT_DIRTY ends clear, and every AC_FRAME_DIRTY but one
        // hidden that had RF_LAYOUT_DIRTY set (game_model.h's LoadSpritesClearDirty). The engine
        // keeps AC_FRAME_DIRTY as a pose reset for UpdateFrames (BehaviourState::refresh_pose),
        // standing for the pose RefreshSpriteFacing set at once (SetSpriteRotationAnimFlags): with
        // the bit cleared, that pose stays and UpdateFrames goes its usual way (rotation_pose, after
        // the frame's Sync). The player's own only draws.
        // The drawing (Session::load_sprites: ProjectAllSprites, LoadSpriteFrames and the status
        // icon's step) reads each RF_LAYOUT_DIRTY in the same pass that clears it: one culled or
        // IF_NO_DRAW that had it is listed (_offScreen, :177-182), one shown reloads its tiles
        // (_frameLoadSprite, :337-341). So it runs with the bits as they are (each body that has
        // one kept for the tick's undo first), and they're cleared after.
        // (ProjectAllSprites stops at the list's end, tst.b (a6); bmi _projDone: the sprites after it
        // keep both marks)
        std::vector<EntityBehaviours::Entity>& entities = c.Entities();
        const std::size_t end = ListEnd(c.bodies);
        std::vector<bool> kept(c.bodies.size(), false);
        for (std::size_t i = 0; i < end; ++i)
        {
            const SpriteBody& body = c.bodies[i];
            kept[i] = body.layout_dirty && (body.state_flags & SpriteBody::SF_HIDDEN);
            if (body.layout_dirty)
            {
                c.Journal().Body(c.bodies, i);
            }
        }
        if (c.GetSession().load_sprites)
        {
            c.GetSession().load_sprites();
        }
        for (std::size_t i = 0; i < end && i < c.bodies.size(); ++i)
        {
            c.bodies[i].layout_dirty = false;
            if (i > 0 && i - 1 < entities.size() && !kept[i] && entities[i - 1].state.refresh_pose)
            {
                BehaviourState& state = entities[i - 1].state;
                // (The ticking entity's own state is the tick's to undo whole)
                if (&state != &c.state)
                {
                    c.Journal().Bool(state.refresh_pose);
                    c.Journal().Bool(state.rotation_pose);
                }
                state.refresh_pose = false;
                state.rotation_pose = true;
            }
        }
    }

    const std::vector<Binding>& PlaybackBindings()
    {
        static const std::vector<Binding> bindings = {
            {"PlaybackInput", 2, &PlaybackInput},
            {"ResetPlayback", 1, &ResetPlayback},
            {"LockPlayerInput", 1, &LockPlayerInput},
            {"RotatePlayer", 2, &RotatePlayer},
        };
        return bindings;
    }
}
