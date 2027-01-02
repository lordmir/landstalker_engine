#include "PlayerActions.h"

#include "Player.h"
#include "PlayerAnimation.h"
#include "RoomEntities.h"
#include "RoomGraphics.h"
#include "state/GameRules.h"
#include "state/GameState.h"

#include <cstdio>

namespace
{
    // The box's sides the probe reads, by facing (NE, SE, SW, NW): _InteractOffsets' rows, which
    // name sprite fields (HitBoxXStart $18, HitBoxXEnd $1A, HitBoxYStart $1C, HitBoxYEnd $1E): the
    // player's side it starts from, the target's it compares, and the lateral axis (x for NE and SW,
    // y for SE and NW)
    enum class Side
    {
        X_START,
        X_END,
        Y_START,
        Y_END,
    };
    struct Row
    {
        Side own;
        Side target;
        bool lateral_x;
    };
    constexpr Row ROWS[4] = {
        {Side::Y_START, Side::Y_END, true},
        {Side::X_END, Side::X_START, false},
        {Side::Y_END, Side::Y_START, true},
        {Side::X_START, Side::X_END, false},
    };

    uint16_t Read(const SpriteBox& box, Side side)
    {
        switch (side)
        {
        case Side::X_START: return box.x_start;
        case Side::X_END: return box.x_end;
        case Side::Y_START: return box.y_start;
        case Side::Y_END: return box.y_end;
        }
        return 0;
    }

    // An address register's movea.w / cmpa.w: the word sign-extended, compared as 32 bits unsigned
    uint32_t Extend(uint16_t word)
    {
        return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(word)));
    }

    // The neighbouring cell in front of the player, by facing (_CounterOffsets: the heightmap's
    // next cell north-east, south-east, south-west or north-west of theirs)
    constexpr int CELL_DX[4] = {0, 1, 0, -1};
    constexpr int CELL_DY[4] = {-1, 0, 1, 0};
    constexpr uint16_t FLOOR_TYPE_BITS = 0x3F;

    std::string Hex(unsigned value, int digits = 2)
    {
        char text[16];
        std::snprintf(text, sizeof text, "$%0*X", digits, value);
        return text;
    }
}

PlayerActions::PlayerActions(Data data_) : data(std::move(data_))
{
}

uint8_t PlayerActions::Bits(const Joypad& pad)
{
    return static_cast<uint8_t>((pad.up ? 0x01 : 0) | (pad.down ? 0x02 : 0) | (pad.left ? 0x04 : 0) | (pad.right ? 0x08 : 0) |
                                (pad.b ? 0x10 : 0) | (pad.c ? 0x20 : 0) | (pad.a ? 0x40 : 0) | (pad.start ? 0x80 : 0));
}

int PlayerActions::Probe(const SpriteList& bodies, const ActionRules::Probe& rules, int reach, Choose choose,
                         const std::function<bool(const SpriteBody&)>& passes, uint16_t shift)
{
    if (bodies.empty())
    {
        return -1;
    }
    const SpriteBody& player = bodies[0];
    const int facing = (player.facing & SpriteBody::FACING_MASK) >> 6;
    const Row& row = ROWS[facing];
    const auto step = static_cast<uint16_t>(rules.steps[static_cast<std::size_t>(facing)]);
    const auto first = static_cast<uint16_t>(Read(player.box, row.own) + step + shift);
    const Side lateral_start = row.lateral_x ? Side::X_START : Side::Y_START;
    const Side lateral_end = row.lateral_x ? Side::X_END : Side::Y_END;
    const uint32_t a2 = Extend(Read(player.box, lateral_start)) + static_cast<uint32_t>(rules.inset);
    const uint32_t a3 = Extend(Read(player.box, lateral_end)) - static_cast<uint32_t>(rules.inset);
    int found = -1;
    uint16_t lowest = 0xFFFF; // d6's word (moveq #-1)
    for (std::size_t i = 1; i < bodies.size(); ++i)
    {
        // tst.w (a0); bmi: the scans' end test (_talkLoop, _puLoop, _chLoop: playeractions.asm:653-655,
        // :541-542, :842-843)
        if (PastListEnd(bodies, i))
        {
            break;
        }
        const SpriteBody& body = bodies[i];
        if (!passes(body))
        {
            continue;
        }
        const uint16_t side = Read(body.box, row.target);
        bool at = false;
        uint16_t probe = first;
        for (int k = 0; k < reach && !at; ++k)
        {
            at = side == probe;
            probe = static_cast<uint16_t>(probe + step);
        }
        if (!at || a2 > Extend(Read(body.box, lateral_end)) || a3 < Extend(Read(body.box, lateral_start)) ||
            player.box.z >= body.box.z_end || player.box.z_end <= body.box.z)
        {
            continue;
        }
        if (choose == Choose::LAST)
        {
            found = static_cast<int>(i);
        }
        else if (body.box.z <= lowest)
        {
            lowest = body.box.z;
            found = static_cast<int>(i);
        }
    }
    if (choose == Choose::LOWEST_Z && (lowest & 0xFF) == 0xFF)
    {
        return -1;
    }
    return found;
}

void PlayerActions::SetWord(const Room& room, int body, uint16_t word)
{
    word_writes.push_back({body, word});
    if (room.behaviours)
    {
        room.behaviours->SetWord(static_cast<std::size_t>(body - 1), word, *room.bodies);
    }
}

void PlayerActions::Log(const Room& room, const std::string& key, const std::string& message)
{
    if (room.log && logged.insert(key).second)
    {
        room.log(message);
    }
}

void PlayerActions::ClearPad(const Room& room)
{
    room.player->FramePad() = Joypad{};
}

void PlayerActions::MaskAC(const Room& room)
{
    Joypad& pad = room.player->FramePad();
    Joypad masked;
    masked.a = pad.a;
    masked.c = pad.c;
    pad = masked;
}

void PlayerActions::EatAC(const Room& room)
{
    if (!room.player->IsPlaybackActive())
    {
        MaskAC(room);
    }
}

void PlayerActions::Run(const Room& room)
{
    sounds.clear();
    word_writes.clear();
    frame_room = room;
    if (!room.player || !room.bodies || room.bodies->empty())
    {
        return;
    }
    // On a ladder (btst #4,(Player_Action).l: ACT_CLIMB) only the meter
    if (room.player->GetState().action & PlayerAnimation::CLIMB)
    {
        UpdateSwordCharge(room);
        return;
    }
    const uint8_t pad = Bits(room.player->FramePad());
    sword_button_mask &= pad;
    // A carry under way steps on (_carryUpdate, before the swing's test); a swing in progress steps
    // on, the meter left as it is (_swingAdvance returns past UpdateSwordCharge)
    if (carry_phase != 0 && data.rules)
    {
        CarryUpdate(room);
        return;
    }
    if (swing_frame != 0 && data.rules)
    {
        SwingAdvance(room);
        return;
    }
    if (sword_button_mask != 0 || (pad & BUTTONS_AC) == 0 || !data.rules)
    {
        UpdateSwordCharge(room);
        return;
    }
    const bool pickup_locked = room.state && room.state->transient.pickup_locked;
    if ((!pickup_locked && CheckPickUp(room)) || CheckOpenChest(room) || CheckTalk(room))
    {
        UpdateSwordCharge(room);
        return;
    }
    const bool cursed = room.state && (room.state->status >> GameState::STATUS_CURSE & 1);
    const bool attack_locked = room.state && room.state->transient.attack_locked;
    if (cursed || attack_locked)
    {
        UpdateSwordCharge(room);
        return;
    }
    SwordSwing(room);
    // Its cost, unless the Golden Statue's timer runs, with a sword equipped (tst.w
    // g_GoldenStatueTimer, tst.b g_EquippedSword; DecreaseSwordCharge); and no fill this frame
    if (room.state && room.state->transient.combat.golden_statue_timer == 0 &&
        (room.state->equipped[GameState::SWORD].value_or(0) & 0xFF) != 0)
    {
        DecreaseSwordCharge(*room.state, data.rules->sword.cost);
    }
}

std::optional<uint8_t> PlayerActions::SignSlot(const ActionRules::Signs& signs, uint8_t floor, uint8_t facing)
{
    // Each range (cmpi.b first / bcs, cmpi.b last / bls): before split facing NE (andi.b #$C0 /
    // bne), from it on facing `facing` (cmpi.b / bne); the first range's wrong facing goes on to
    // the second's test (_talkChkSigns2), the second's to the scan (_talkScan). The slot: subq.b /
    // subi.b base, andi.b slot_mask, and the second's addq.b offset, in a byte.
    for (std::size_t bank = 0; bank < 2; ++bank)
    {
        if (floor < signs.first[bank] || floor > signs.last[bank])
        {
            continue;
        }
        const bool faces = floor < signs.split[bank] ? facing == 0 : facing == signs.facing;
        if (!faces)
        {
            continue;
        }
        const auto slot = static_cast<uint8_t>(static_cast<uint8_t>(floor - signs.base[bank]) & signs.slot_mask);
        return bank == 0 ? slot : static_cast<uint8_t>(slot + signs.offset);
    }
    return std::nullopt;
}

void PlayerActions::IncrementSwordCharge(GameState& state, const ActionRules::SwordCharge& rules)
{
    // The statue's rate while its timer runs (counted down whether or not the meter fills), else the
    // first ring's that is worn (cmpi.b g_EquippedRing), else the base; added unless the meter is at
    // full or more (bcc), then held to full (bls), in a word
    uint16_t& timer = state.transient.combat.golden_statue_timer;
    uint16_t rate = rules.base_rate;
    if (timer != 0)
    {
        --timer;
        rate = rules.statue_rate;
    }
    else
    {
        const auto ring = static_cast<uint8_t>(state.equipped[GameState::RING].value_or(0));
        if (ring == rules.rings[0])
        {
            rate = rules.ring_rates[0];
        }
        else if (ring == rules.rings[1])
        {
            rate = rules.ring_rates[1];
        }
    }
    const uint16_t full = state.rules ? state.rules->sword_charge_full : 0;
    uint16_t& meter = state.transient.sword_charge;
    if (meter >= full)
    {
        return;
    }
    meter = static_cast<uint16_t>(meter + rate);
    if (meter > full)
    {
        meter = full;
    }
}

void PlayerActions::DecreaseSwordCharge(GameState& state, uint16_t amount)
{
    uint16_t& meter = state.transient.sword_charge;
    meter = static_cast<uint16_t>(meter - amount);
    if (static_cast<int16_t>(meter) < 0)
    {
        meter = 0;
    }
}

uint8_t PlayerActions::PrimedSword(const ActionRules::Sword& rules, uint16_t meter, uint8_t equipped)
{
    if (meter < rules.prime_at)
    {
        return 0;
    }
    for (const uint8_t sword : rules.primes)
    {
        if (equipped == sword)
        {
            return sword;
        }
    }
    return rules.prime_default;
}

bool PlayerActions::SwordWallClinks(SpriteList& bodies, const HeightmapCells& cells, uint16_t reach)
{
    // Grown forward and to one side (NE: YStart and XEnd; SE and SW, bls #DIR_SW: XEnd and YEnd;
    // NW: XStart and YEnd), GetHighestFloorUnder with d7.b = $FF (every floor: they are at most
    // $F0, whatever d7's high byte), the box put back (move.l of both pairs); a floor above z
    // (cmp.w / bhi) clinks
    SpriteBody& player = bodies[0];
    const SpriteBox saved = player.box;
    const uint8_t facing = player.facing & SpriteBody::FACING_MASK;
    if (facing == 0)
    {
        player.box.y_start = static_cast<uint16_t>(player.box.y_start - reach);
        player.box.x_end = static_cast<uint16_t>(player.box.x_end + reach);
    }
    else if (facing <= 0x80)
    {
        player.box.x_end = static_cast<uint16_t>(player.box.x_end + reach);
        player.box.y_end = static_cast<uint16_t>(player.box.y_end + reach);
    }
    else
    {
        player.box.x_start = static_cast<uint16_t>(player.box.x_start - reach);
        player.box.y_end = static_cast<uint16_t>(player.box.y_end + reach);
    }
    constexpr uint16_t EVERY_FLOOR = 0xFFFF;
    const uint16_t floor = cells ? GetHighestFloorUnder(bodies, 0, cells, EVERY_FLOOR).floor : 0;
    player.box = saved;
    return floor > player.box.z;
}

void PlayerActions::UpdateSwordCharge(const Room& room)
{
    // IncrementSwordCharge, with a sword equipped (tst.b g_EquippedSword)
    if (data.rules && room.state && (room.state->equipped[GameState::SWORD].value_or(0) & 0xFF) != 0)
    {
        IncrementSwordCharge(*room.state, data.rules->sword_charge);
    }
}

void PlayerActions::SwordSwing(const Room& room)
{
    // Its first frame and ACT_ATTACK1 (andi.w #$F8FF, ori.w), the pad's A and C only unless buttons
    // are played, the latch, the swing's sound, and the charge primed (the word g_ChargedSwordW:
    // g_ChargedSword its low byte), every swing
    const ActionRules::Sword& rules = data.rules->sword;
    swing_frame = rules.start;
    uint16_t& action = room.player->Action();
    action = static_cast<uint16_t>((action & ~ATTACK_MASK) | ATTACK1);
    EatAC(room);
    sword_button_mask = BUTTONS_AC;
    sounds.push_back(static_cast<uint8_t>(rules.swing_sound));
    if (room.state)
    {
        const auto equipped = static_cast<uint8_t>(room.state->equipped[GameState::SWORD].value_or(0));
        room.state->transient.combat.charged_sword = PrimedSword(rules, room.state->transient.sword_charge, equipped);
    }
}

void PlayerActions::SwingAdvance(const Room& room)
{
    // A frame on (addq.b), ACT_ATTACK1; from attack2 on the wall check (a clink ends it) and
    // ACT_ATTACK2, from attack3 ACT_ATTACK3, from attack4 ACT_ATTACK4, and at end over (the attack
    // bits cleared, g_SwordSwingFrame 0). Then _swingTail: on the ground, and unless buttons are
    // played, the pad's A and C only.
    const ActionRules::Sword& rules = data.rules->sword;
    uint16_t& action = room.player->Action();
    const SwingStep step = AdvanceSwing(rules, swing_frame, action,
                                        [&room, &rules] { return SwordWallClinks(*room.bodies, room.cells, rules.wall_reach); });
    swing_frame = step.frame;
    action = step.action;
    if (step.clink)
    {
        sounds.push_back(static_cast<uint8_t>(rules.clink_sound));
    }
    if (step.eat)
    {
        EatAC(room);
    }
}

PlayerActions::SwingStep PlayerActions::AdvanceSwing(const ActionRules::Sword& rules, uint8_t frame, uint16_t action,
                                                     const std::function<bool()>& clinks)
{
    SwingStep step;
    step.frame = static_cast<uint8_t>(frame + 1);
    step.action = action;
    const auto set = [&step](uint16_t attack) { step.action = static_cast<uint16_t>((step.action & ~ATTACK_MASK) | attack); };
    set(ATTACK1);
    bool over = false;
    if (step.frame >= rules.attack2)
    {
        step.clink = clinks();
        over = step.clink;
        if (!step.clink)
        {
            set(ATTACK2);
            if (step.frame >= rules.attack3)
            {
                set(ATTACK3);
                if (step.frame >= rules.attack4)
                {
                    set(ATTACK4);
                    over = step.frame >= rules.end;
                }
            }
        }
    }
    if (over)
    {
        step.action = static_cast<uint16_t>(step.action & ~ATTACK_MASK);
        step.frame = 0;
    }
    step.eat = !(step.action & (SpriteBody::ACT_FALL | SpriteBody::ACT_JUMP));
    return step;
}

namespace
{
    // The pick-up and put-down's own commands: a sprite being thrown or put down isn't taken
    // (BHV_THROWN_OBJECT, BHV_PUT_DOWN_OBJECT: CheckPickUpEntity's cmpi.b #...,BehavCmd); an item's
    // (ThrownItem, PutDownItem) is, in flight or sliding
    bool Liftable(const SpriteBody& body, const ActionRules::CarryCommands& commands)
    {
        const auto command = static_cast<uint8_t>(body.behaviour_param & 0xFF);
        return (body.interact & SpriteBody::IF_LIFTABLE) && command != commands.thrown && command != commands.put_down;
    }
}

int PlayerActions::PickUpUnder(const SpriteList& bodies, const ActionRules& rules)
{
    // _puUnderLoop: not hidden, on the player, liftable, not thrown or put down; to the list's end
    // (tst.w (a4); bmi _puScan, playeractions.asm:514-516)
    for (std::size_t i = 1; i < bodies.size(); ++i)
    {
        if (PastListEnd(bodies, i))
        {
            break;
        }
        const SpriteBody& body = bodies[i];
        if (!(body.state_flags & SpriteBody::SF_HIDDEN) && body.underneath == 0 && Liftable(body, rules.carry_commands))
        {
            return static_cast<int>(i);
        }
    }
    return -1;
}

int PlayerActions::ChestInFront(const SpriteList& bodies, const ActionRules& rules)
{
    return Probe(bodies, rules.probe, rules.probe.reach, Choose::LOWEST_Z, [&](const SpriteBody& body) {
        return body.graphic == rules.chest.graphic && !(body.state_flags & SpriteBody::SF_HIDDEN);
    });
}

int PlayerActions::PickUpFront(const SpriteList& bodies, const ActionRules& rules)
{
    // In front (no hidden test): one that talks only if it faces the player
    if (bodies.empty())
    {
        return -1;
    }
    const uint8_t facing = bodies[0].facing & SpriteBody::FACING_MASK;
    return Probe(bodies, rules.probe, rules.probe.reach, Choose::LOWEST_Z, [&](const SpriteBody& body) {
        return Liftable(body, rules.carry_commands) && (!(body.interact & IF_TALKABLE) || ((body.facing & SpriteBody::FACING_MASK) ^ 0x80) == facing);
    });
}

bool PlayerActions::CheckPickUp(const Room& room)
{
    SpriteList& bodies = *room.bodies;
    const auto validate = [&]() {
        // ValidateSpritePosition on the player: the sprite it collides with, -1 a floor or a
        // barrier (a1 then reads ROM, never liftable), or -2 if nothing stops it
        const int sprite = CheckForCollision(bodies, 0, bodies[0].box);
        if (sprite >= 0)
        {
            return sprite;
        }
        return ValidateSpritePosition(bodies, 0, room.cells) ? -2 : -1;
    };
    int target = -1;
    // The player's own box overlaps one that can be picked up (bcs; btst #IF_LIFTABLE,InteractFlags(a1))
    const int blocked = validate();
    if (blocked >= 0 && (bodies[static_cast<std::size_t>(blocked)].interact & SpriteBody::IF_LIFTABLE))
    {
        target = blocked;
    }
    // One standing on the player
    if (target < 0)
    {
        target = PickUpUnder(bodies, *data.rules);
    }
    if (target < 0)
    {
        // In front
        const int front = PickUpFront(bodies, *data.rules);
        if (front < 0)
        {
            return false;
        }
        // Room above the head for it (add.w Height, ValidateSpritePosition): else the blocker, if
        // it can be picked up; else nothing (tst.b d0: carry clear)
        SpriteBox& box = bodies[0].box;
        const uint16_t head = box.z_end;
        box.z_end = static_cast<uint16_t>(box.z_end + bodies[static_cast<std::size_t>(front)].height);
        const int above = validate();
        box.z_end = head;
        if (above == -2)
        {
            target = front;
        }
        else if (above >= 0 && (bodies[static_cast<std::size_t>(above)].interact & SpriteBody::IF_LIFTABLE))
        {
            target = above;
        }
        else
        {
            return false;
        }
    }
    // The player's head raised by its height (add.w Height(a4),Player_HitBoxZEnd: on every path, by
    // the sprite taken's), then _puGrab: the carry's first phase, the sprite's behaviour saved
    // (SavedBehaviourLUTPtr, SavedBehavParam, SavedBehavCmd, SavedSpeed), it carried
    // (g_CarriedEntity), the pad cleared, the latch, and the grab's sound
    SpriteBody& object = bodies[static_cast<std::size_t>(target)];
    room.player->SetHead(static_cast<uint16_t>(bodies[0].box.z_end + object.height));
    carry_phase = data.rules->carry.start;
    if (room.behaviours)
    {
        room.behaviours->SaveBehaviour(static_cast<std::size_t>(target - 1), object.speed);
    }
    carried = target;
    ClearPad(room);
    sword_button_mask = BUTTONS_AC;
    sounds.push_back(static_cast<uint8_t>(data.rules->carry.grab_sound));
    return true;
}

void PlayerActions::CarryUpdate(const Room& room)
{
    const ActionRules::Carry& rules = data.rules->carry;
    UpdateSwordCharge(room);
    SpriteList& bodies = *room.bodies;
    // Parked (its X byte $7F: an item used up, a sprite hidden): the carry is over
    if (!carried || *carried <= 0 || static_cast<std::size_t>(*carried) >= bodies.size() ||
        bodies[static_cast<std::size_t>(*carried)].parked != SpriteBody::Parked::NO)
    {
        CarryEnd(room);
        return;
    }
    SpriteBody& object = bodies[static_cast<std::size_t>(*carried)];
    uint16_t& action = room.player->Action();
    const auto pose = [&action](uint16_t bits) {
        action = static_cast<uint16_t>((action & ~PlayerAnimation::CARRY_MASK) | bits);
    };
    const uint8_t phase = ++carry_phase;
    if (phase == rules.grab)
    {
        object.state_flags |= SpriteBody::SF_GRABBED;
    }
    // Crouching ($40); lifting ($80), from lift with the object lift_height above the player's
    // feet, gravity off (its top left where it was); holding ($C0), from carried carried
    pose(0x0040);
    if (phase < rules.lift)
    {
        EatAC(room);
        return;
    }
    if (phase == rules.lift)
    {
        object.box.z = static_cast<uint16_t>(bodies[0].box.z + rules.lift_height);
        object.fall_rate |= SpriteBody::FALL_RATE_NO_GRAVITY;
    }
    pose(0x0080);
    if (phase < rules.carried)
    {
        EatAC(room);
        return;
    }
    if (phase == rules.carried)
    {
        object.state_flags |= SpriteBody::SF_CARRIED;
        object.state_flags = static_cast<uint8_t>(object.state_flags & ~SpriteBody::SF_GRABBED);
    }
    pose(PlayerAnimation::CARRY_BOTH);
    if (phase < rules.hold)
    {
        EatAC(room);
        return;
    }
    if (phase > rules.hold)
    {
        ThrowPhase(room, object, phase);
        return;
    }
    // Held (the phase back to held): A or C, once the latch is clear, puts it down on the ground or
    // arms a throw in the air; the pad isn't masked
    --carry_phase;
    if (sword_button_mask != 0)
    {
        return;
    }
    const uint8_t pad = Bits(room.player->FramePad());
    if ((pad & BUTTONS_AC) == 0)
    {
        return;
    }
    sword_button_mask = BUTTONS_AC;
    if ((action & (SpriteBody::ACT_FALL | SpriteBody::ACT_JUMP)) == 0)
    {
        PutDown(room, object);
        return;
    }
    // FIX_COLL_2: room for it throw_raise higher, else nothing (the phase held)
    if (rules.checks_headroom && rules.throw_raise)
    {
        const uint16_t raise = *rules.throw_raise;
        object.box.z = static_cast<uint16_t>(object.box.z + raise);
        object.box.z_end = static_cast<uint16_t>(object.box.z_end + raise);
        if (!ValidateSpritePosition(bodies, *carried, room.cells))
        {
            object.box.z = static_cast<uint16_t>(object.box.z - raise);
            object.box.z_end = static_cast<uint16_t>(object.box.z_end - raise);
            return;
        }
    }
    // _armThrow: dropped (ThrownObject from phase 0), or with a direction held thrown (from aimed)
    throw_behaviour = data.rules->carry_commands.thrown;
    ++carry_phase;
    if (pad & 0x0F)
    {
        throw_behaviour = static_cast<uint16_t>(throw_behaviour | data.rules->thrown.aimed << 8);
    }
}

void PlayerActions::PutDown(const Room& room, SpriteBody& object)
{
    const ActionRules::Carry& rules = data.rules->carry;
    SpriteList& bodies = *room.bodies;
    const SpriteBody& player = bodies[0];
    const int index = *carried;
    // _placeCarriedFwd: raised, moved put_down_step forward (_moveEntityFwd: the centre, the box
    // along that axis, the cell byte the centre's), validated; refused, lowered again (the move
    // kept: the next UpdateCarriedSpritePos puts it back) and nothing more, the phase held
    object.box.z = static_cast<uint16_t>(object.box.z + rules.put_down_raise);
    object.box.z_end = static_cast<uint16_t>(object.box.z_end + rules.put_down_raise);
    const int old_x = object.cell_x;
    const int old_y = object.cell_y;
    const uint8_t facing = player.facing & SpriteBody::FACING_MASK;
    const uint16_t step = rules.put_down_step;
    const auto move = [step](uint16_t& centre, uint16_t& start, uint16_t& end, int& cell, bool add) {
        const auto by = [step, add](uint16_t value) { return static_cast<uint16_t>(add ? value + step : value - step); };
        centre = by(centre);
        start = by(start);
        end = by(end);
        cell = centre >> 4;
    };
    if (facing == SpriteBody::FACING_NE || facing == SpriteBody::FACING_SW)
    {
        move(object.centre_y, object.box.y_start, object.box.y_end, object.cell_y, facing == SpriteBody::FACING_SW);
    }
    else
    {
        move(object.centre_x, object.box.x_start, object.box.x_end, object.cell_x, facing == SpriteBody::FACING_SE);
    }
    if (!ValidateSpritePosition(bodies, index, room.cells))
    {
        object.box.z = static_cast<uint16_t>(object.box.z - rules.put_down_raise);
        object.box.z_end = static_cast<uint16_t>(object.box.z_end - rules.put_down_raise);
        return;
    }
    // Put down: the head lowered by its height (a word), not carried, gravity on, ACT_REFRESH; its
    // HeightmapOffset (the player's cell) moved a cell the way they face, its ground that cell's
    // word and FloorHeight its high byte << 4; the drop's sound unless silent_flag
    room.player->SetHead(static_cast<uint16_t>(bodies[0].box.z_end - object.height));
    object.state_flags = static_cast<uint8_t>(object.state_flags & ~SpriteBody::SF_CARRIED);
    object.fall_rate = static_cast<uint8_t>(object.fall_rate & ~SpriteBody::FALL_RATE_NO_GRAVITY);
    constexpr uint16_t ACT_REFRESH = 0x4000;
    object.action |= ACT_REFRESH;
    const int way = facing >> 6;
    if (room.cells)
    {
        object.ground = room.cells(old_x + CELL_DX[way], old_y + CELL_DY[way]);
    }
    object.floor_height = static_cast<uint8_t>((object.ground >> 8) << 4);
    if (!(room.state && room.state->flags.IsSet(rules.silent_flag)))
    {
        sounds.push_back(static_cast<uint8_t>(rules.drop_sound));
    }
    ++carry_phase;
    MaskAC(room);
    throw_behaviour = 0;
    // On a platform that moves (Player_SpriteUnderneath, its Action1's walk bits): the object slides
    // its way at its speed (PutDownObject, or PutDownItem for an item), a phase later if the
    // platform comes at the player (delay)
    const int under = bodies[0].underneath;
    if (under < 0 || static_cast<std::size_t>(under) >= bodies.size())
    {
        return;
    }
    const SpriteBody& platform = bodies[static_cast<std::size_t>(under)];
    if ((platform.action & SpriteBody::ACT_WALK_MASK) == 0)
    {
        return;
    }
    object.speed = static_cast<uint8_t>(platform.speed & 0x0F);
    const uint8_t platform_facing = platform.facing & SpriteBody::FACING_MASK;
    object.facing = static_cast<uint8_t>((object.facing & ~SpriteBody::FACING_MASK) | platform_facing);
    SetWord(room, index, PlatformPutDownWord(*data.rules, static_cast<uint8_t>(object.behaviour_param & 0xFF), facing, platform_facing));
}

uint16_t PlayerActions::PlatformPutDownWord(const ActionRules& rules, uint8_t command, uint8_t facing, uint8_t platform_facing)
{
    const ActionRules::CarryCommands& commands = rules.carry_commands;
    const uint8_t cmd = command == commands.item ? commands.put_down_item : commands.put_down;
    const uint8_t param = static_cast<uint8_t>((facing ^ 0x80) & SpriteBody::FACING_MASK) == (platform_facing & SpriteBody::FACING_MASK)
                              ? rules.carry.delay
                              : 0;
    return static_cast<uint16_t>(param << 8 | cmd);
}

void PlayerActions::ThrowPhase(const Room& room, SpriteBody& object, uint8_t phase)
{
    const ActionRules::Carry& rules = data.rules->carry;
    SpriteList& bodies = *room.bodies;
    uint16_t& action = room.player->Action();
    const auto pose = [&action](uint16_t bits) {
        action = static_cast<uint16_t>((action & ~PlayerAnimation::CARRY_MASK) | bits);
    };
    pose(0x0080);
    if (phase < rules.release)
    {
        EatAC(room);
        return;
    }
    if (phase == rules.release)
    {
        // Released, if armed: the word (an item's ThrownObject its ThrownItem), the player's
        // facing, the head lowered by its height in a byte (sub.b), not carried, gravity on, the
        // throw's sound
        if (throw_behaviour != 0)
        {
            const ActionRules::CarryCommands& commands = data.rules->carry_commands;
            uint16_t word = throw_behaviour;
            if (static_cast<uint8_t>(object.behaviour_param & 0xFF) == commands.item && (word & 0xFF) == commands.thrown)
            {
                word = static_cast<uint16_t>((word & 0xFF00) | commands.thrown_item);
            }
            SetWord(room, *carried, word);
            object.facing = static_cast<uint8_t>((object.facing & ~SpriteBody::FACING_MASK) |
                                                 (bodies[0].facing & SpriteBody::FACING_MASK));
            const uint16_t head = bodies[0].box.z_end;
            room.player->SetHead(static_cast<uint16_t>((head & 0xFF00) | ((head - object.height) & 0xFF)));
            object.state_flags = static_cast<uint8_t>(object.state_flags & ~SpriteBody::SF_CARRIED);
            object.fall_rate = static_cast<uint8_t>(object.fall_rate & ~SpriteBody::FALL_RATE_NO_GRAVITY);
            sounds.push_back(rules.throw_sound);
        }
        EatAC(room);
        return;
    }
    pose(0x0040);
    if (phase < rules.end)
    {
        EatAC(room);
        return;
    }
    CarryEnd(room);
}

void PlayerActions::CarryEnd(const Room& room)
{
    carry_phase = 0;
    carried.reset();
    EatAC(room);
}

void PlayerActions::EndCarry(uint16_t lower)
{
    // EB_Item, the item used up: subi.w #$10,(Player_HitBoxZEnd); clr.b (g_CarryPhase); clr.w
    // (g_CarriedEntity)
    if (frame_room.player)
    {
        frame_room.player->SetHead(static_cast<uint16_t>(frame_room.player->GetState().head - lower));
    }
    carry_phase = 0;
    carried.reset();
}

void PlayerActions::ShopItemPickUp(std::size_t index, uint8_t item, std::function<void(bool used_up)> after)
{
    // EB_Item: g_ShopItemId = GoldOrChestContents, then RunShopItemPickUp
    started_sequence = false;
    ram.shop_item = item;
    const Room& room = frame_room;
    if (!data.rules)
    {
        after((ram.shop_item & 0x80) != 0);
        return;
    }
    // FindShopForRoom (by g_OriginalRoom): none, GainItem; one, RunShopDialogue(+8, +4)
    const uint16_t original = room.state ? room.state->original_room : room.room;
    if (!data.shop || !data.shop(original))
    {
        // GainItem: the archive's (Room::scripts), else the engine's own
        if (room.scripts)
        {
            std::string why;
            if (ActionScripts::Run run = room.scripts->GainItem(why))
            {
                sequence.Clear();
                started_sequence = true;
                sequence.Run(std::move(run), "gain item");
                sequence.Apply([this, done = std::move(after)]() { done((ram.shop_item & 0x80) != 0); }, "item lifted");
                return;
            }
            Log(room, "gain item script", "GainItem can't run as the archive's (" + why + "): the engine's own in its place");
        }
        GainItem(room, index, item, std::move(after));
        return;
    }
    if (!RunShopDialogue(room, ShopEvent::PICKUP, index, &after))
    {
        // (Nothing stopped the game: the item's used up only if a script said so, and none runs)
        after((ram.shop_item & 0x80) != 0);
    }
}

void PlayerActions::LootItem(std::size_t index, uint8_t item, std::function<void()> after)
{
    // EB_Loot (spritebehaviours.asm:1366-1394): GetItem (a Life Stock's gains and the room's sold
    // flag; the HUD's refresh is the engine's every frame), g_CurrentTextItem; then
    // FlushDMACopyQueue's frame, SetUpTextbox, PrintString (the found string, or DE's
    // GetItemFoundString index), SetUpTextDisplay; then the despawn (after)
    started_sequence = false;
    const Room& room = frame_room;
    GameState* state = room.state;
    if (state && item < state->inventory.Count())
    {
        const std::optional<uint16_t> sold_flag = room.graphics ? room.graphics->info.lifestock_flag : std::nullopt;
        GameRules::GiveItem(*state, item, sold_flag);
    }
    else if (state)
    {
        Log(room, "loot item " + std::to_string(item), "A dropped item " + Hex(item) +
            " is past the inventory's items (the game's GetItem writes past its table): not given");
    }
    if (!data.rules || (!data.rules->loot.found && !data.rules->loot.found_article))
    {
        after();
        return;
    }
    sequence.Clear();
    started_sequence = true;
    TextRequest text;
    text.kind = TextRequest::Kind::GAIN_ITEM;
    text.item = item;
    text.entity = static_cast<int>(index);
    if (data.rules->loot.found)
    {
        text.string_id = *data.rules->loot.found;
    }
    else
    {
        text.article_index = data.rules->loot.found_article;
        ResolveFoundString(room, text);
    }
    sequence.Wait(1);
    sequence.OpenText(ActionSequence::TEXT_OPEN_FRAMES);
    sequence.Print(text);
    sequence.CloseText();
    sequence.Apply([after]() { after(); }, "loot taken");
}

void PlayerActions::ShopItemPutDown(std::size_t index, uint8_t item, std::function<void(bool used_up)> after)
{
    // EB_Item: g_ShopItemId = GoldOrChestContents, then RunShopItemPutDown: RunShopDialogue(+$A, +6),
    // whose gates fail outside a shop
    started_sequence = false;
    ram.shop_item = item;
    const Room& room = frame_room;
    if (!data.rules || !RunShopDialogue(room, ShopEvent::PUT_DOWN, index, &after))
    {
        after((ram.shop_item & 0x80) != 0);
    }
}

const char* PlayerActions::ShopEventName(ShopEvent event)
{
    switch (event)
    {
    case ShopEvent::ENTER:
        return "OnEnter";
    case ShopEvent::LEAVE:
        return "OnLeave";
    case ShopEvent::PICKUP:
        return "OnPickup";
    case ShopEvent::PUT_DOWN:
        return "OnPutDown";
    case ShopEvent::STEAL:
        return "OnSteal";
    }
    return "?";
}

bool PlayerActions::RunShopEvent(const Room& room, ShopEvent event)
{
    started_sequence = false;
    frame_room = room;
    if (!data.rules)
    {
        return false;
    }
    sequence.Clear();
    return RunShopDialogue(room, event);
}

std::optional<uint16_t> PlayerActions::ItemPrice(uint8_t item) const
{
    // GetItemProperties: ItemProperties by the id & $3F (the release's mask), its buy price
    if (!data.types || !data.spawn_rules || !data.rules)
    {
        return std::nullopt;
    }
    const auto type = data.types->find(static_cast<uint16_t>(data.spawn_rules->first_item_type + (item & data.rules->shop.item_mask)));
    if (type == data.types->end() || !type->second.item_properties)
    {
        return std::nullopt;
    }
    return type->second.item_properties->price;
}

std::optional<int32_t> PlayerActions::SellPrice(const ShopRecord& shop, const ActionRules::Shop& rules, uint8_t item,
                                                std::optional<uint16_t> price)
{
    if (!price)
    {
        return std::nullopt;
    }
    // cmpi.w #ITM_LIFESTOCK,d0 on the whole id; muls.w (the price a signed word, the modifier an
    // unsigned byte); asr.l
    const uint8_t modifier = item == rules.lifestock ? shop.lifestock_price_modifier : shop.price_modifier;
    const int32_t product = static_cast<int32_t>(static_cast<int16_t>(*price)) * modifier;
    return product >> rules.price_shift;
}

const ShopSpecialItem* PlayerActions::FindSpecialItem(const ShopRecord& shop, uint8_t item)
{
    // The first record whose item byte is the shop item's (the table ends at a negative one): its
    // room any (negative) or g_OriginalRoom, which the shop's list (the original room's) holds only
    for (const ShopSpecialItem& special : shop.special)
    {
        if (special.item == item)
        {
            return &special;
        }
    }
    return nullptr;
}

bool PlayerActions::RunShopDialogue(const Room& room, ShopEvent event, std::optional<std::size_t> index,
                                    std::function<void(bool used_up)>* after)
{
    const uint16_t original = room.state ? room.state->original_room : room.room;
    const std::string where = std::string(ShopEventName(event)) + " in room " + std::to_string(room.room);
    // GetSpriteDialogue: the room's sprites from the first after the player to the table's end (or
    // a negative X word: a cutscene's X with bit 7 set), the first talkable one (IF_TALKABLE) whose
    // dialogue is slot 0 (Dialogue & $FC), any parked ($7F7F) passed over; hidden or not, however
    // many there are
    const RoomGraphics* graphics = room.graphics;
    const SpriteList& bodies = *room.bodies;
    bool found = false;
    for (std::size_t i = 1; graphics && i < bodies.size() && i - 1 < graphics->entities.size(); ++i)
    {
        if (bodies[i].list_end)
        {
            break;
        }
        if (bodies[i].parked == SpriteBody::Parked::XY)
        {
            continue;
        }
        if ((bodies[i].interact & IF_TALKABLE) && graphics->entities[i - 1].dialogue == 0)
        {
            found = true;
            break;
        }
    }
    if (!found)
    {
        Log(room, "shop speaker " + std::to_string(room.room), where + ": no talkable sprite with dialogue slot 0 "
            "(GetSpriteDialogue): the shop says nothing");
        return false;
    }
    // clr.b g_currentSpeakerScriptID, then GetSpeakerCharacter by g_OriginalRoom (its voice too)
    speaker_slot = 0;
    std::optional<std::vector<uint16_t>> characters;
    if (data.characters)
    {
        characters = data.characters(original);
    }
    if (!characters)
    {
        Log(room, "shop room " + std::to_string(original), where + ": room " + std::to_string(original) +
            " has no characters (GetDialogueForRoom finds none): the shop says nothing");
        return false;
    }
    talk_sfx = SpeakerSfx(room, 0);
    if (characters->empty())
    {
        Log(room, "shop slot " + std::to_string(original), where + ": room " + std::to_string(original) +
            " has no character for dialogue slot 0: the shop says nothing");
        return false;
    }
    speaker = (*characters)[0];
    // FindShopOrError: the original room's ShopScript record ("? ERROR" only in the game's debug mode)
    const std::optional<ShopRecord> shop = data.shop ? data.shop(original) : std::nullopt;
    if (!shop)
    {
        Log(room, "shop record " + std::to_string(original), where + ": room " + std::to_string(original) +
            " has no ShopScript record (FindShopOrError): the shop says nothing");
        return false;
    }
    // The item events: RunShopSpecialItemScript, which prices the item first (GetItemShopSellPrice:
    // g_TextItemSlot1, g_PrintNumericDwordValue), its record's word if one matches; else the record's
    const ShopAction* action = nullptr;
    bool special = false;
    switch (event)
    {
    case ShopEvent::ENTER:
        action = &shop->on_enter;
        break;
    case ShopEvent::LEAVE:
        action = &shop->on_leave;
        break;
    case ShopEvent::PICKUP:
    case ShopEvent::PUT_DOWN:
    case ShopEvent::STEAL:
    {
        const std::size_t column = event == ShopEvent::PICKUP ? 0 : event == ShopEvent::PUT_DOWN ? 1 : 2;
        if (const ShopSpecialItem* item = FindSpecialItem(*shop, ram.shop_item))
        {
            if (column >= item->actions.size())
            {
                // (A record shorter than the column: the game runs the word after it, the next
                // record's bytes. The archive has the record's own words only.)
                Log(room, "shop special " + std::to_string(original) + " " + std::to_string(ram.shop_item) + " " + std::to_string(column),
                    where + ": the special item " + Hex(ram.shop_item) + "'s record has no word for " + ShopEventName(event) +
                    " (the game reads past the record): the shop says nothing");
                return false;
            }
            action = &item->actions[column];
            special = true;
        }
        else
        {
            action = event == ShopEvent::PICKUP ? &shop->on_pickup : event == ShopEvent::PUT_DOWN ? &shop->on_put_down : &shop->on_steal;
        }
        break;
    }
    }
    return RunShopAction(room, event, *shop, *action, special, *speaker, index, after);
}

bool PlayerActions::RunShopAction(const Room& room, ShopEvent event, const ShopRecord& shop, const ShopAction& action, bool special,
                                  uint16_t character, std::optional<std::size_t> index, std::function<void(bool used_up)>* after)
{
    const uint16_t original = room.state ? room.state->original_room : room.room;
    const ActionRules::Shop& rules = data.rules->shop;
    // RunTextCmd: a ScriptJump's routine. CS_NULL is a bare rts; GainItem (the special items' in
    // Room307) the game's, run for real.
    if (action.kind == ShopAction::Kind::CODE && action.code == "CS_NULL")
    {
        return false;
    }
    // The archive's script, run (Room::scripts); the speaker as GetSpeakerCharacter left them
    if (room.scripts)
    {
        ActionScripts::Speaker who;
        who.character = character;
        who.sfx = talk_sfx;
        who.slot = 0;
        who.entity = index ? static_cast<int>(*index) : -1;
        who.kind = TextRequest::Kind::SHOP;
        std::optional<int> column;
        if (special)
        {
            column = static_cast<int>(event == ShopEvent::PICKUP     ? Landstalker::Dialogue::PICK_UP_COLUMN
                                      : event == ShopEvent::PUT_DOWN ? Landstalker::Dialogue::PUT_DOWN_COLUMN
                                                                     : Landstalker::Dialogue::STEAL_COLUMN);
        }
        std::string why;
        if (ActionScripts::Run run = room.scripts->Shop(who, original, static_cast<int>(event), column, why))
        {
            sequence.Clear();
            started_sequence = true;
            sequence.Run(std::move(run), "shop script");
            if (after)
            {
                // EB_Item goes on once the dialogue returns: the item used up if the script set
                // g_ShopItemId negative (a buy, GainItem)
                sequence.Apply([this, done = std::move(*after)]() { done((ram.shop_item & 0x80) != 0); }, "shop event over");
            }
            return true;
        }
        Log(room, "shop script " + std::to_string(original) + " " + std::to_string(static_cast<int>(event)) + " " +
            std::to_string(ram.shop_item), std::string(ShopEventName(event)) + " in room " + std::to_string(original) +
            " can't run (" + why + "): a placeholder text in its place");
    }
    if (action.kind == ShopAction::Kind::CODE && action.code == "GainItem" && index && after)
    {
        GainItem(room, *index, ram.shop_item, std::move(*after));
        return true;
    }
    // Anything else (the shop scripts and their routines) isn't run yet: in its place a text saying
    // what would run, in the textbox as a script's first text opens it, closed after it. The item
    // and its price for the item events (as GetItemShopSellPrice sets them), the speaker's name first
    // (text items pop in order). Nothing is consumed, paid or given.
    const bool item_event = event == ShopEvent::PICKUP || event == ShopEvent::PUT_DOWN || event == ShopEvent::STEAL;
    const std::optional<int32_t> price = SellPrice(shop, rules, ram.shop_item, ItemPrice(ram.shop_item));
    TextRequest text;
    text.kind = TextRequest::Kind::SHOP;
    text.speaker = character;
    text.talk_sfx = talk_sfx;
    text.slot = 0;
    text.entity = index ? static_cast<int>(*index) : -1;
    std::string line = "{INSERT_SPEAKER_NAME}" + std::string(ShopEventName(event));
    if (item_event)
    {
        text.item = ram.shop_item;
        text.number = static_cast<uint32_t>(price.value_or(0));
        line += " {INSERT_ITEM_NAME} {INSERT_NUMBER} golds";
        if (!price)
        {
            Log(room, "shop price " + std::to_string(ram.shop_item), "The shop item " + Hex(ram.shop_item) +
                " has no price (no item type for it): shown as 0");
        }
    }
    const std::string what = action.kind == ShopAction::Kind::SCRIPT ? "script " + Hex(action.script, 4) : "code " + action.code;
    line += "{NEWLINE}Shop " + std::to_string(original) + " (x" + std::to_string(shop.price_modifier) + "/" +
            std::to_string(1u << rules.price_shift) + "): " + (special ? "special " : "") + what;
    if (event == ShopEvent::PUT_DOWN && action.kind == ShopAction::Kind::CODE && action.code.rfind("Shop_", 0) == 0)
    {
        // A buy (HandleShopInteraction's RemoveGold: price > gold, unsigned, is too little), told,
        // not done
        const uint16_t gold = room.state ? room.state->gold : 0;
        const bool enough = static_cast<uint16_t>(price.value_or(0)) <= gold;
        line += "{NEWLINE}gold " + std::to_string(gold) + ": " + (enough ? "enough" : "not enough");
    }
    line += "{WAIT_FOR_INPUT}";
    text.text = line;
    sequence.Clear();
    started_sequence = true;
    sequence.OpenText(ActionSequence::TEXT_OPEN_FRAMES);
    sequence.Print(std::move(text));
    sequence.CloseText();
    if (after)
    {
        // EB_Item goes on once the dialogue returns: the item used up only if a script set
        // g_ShopItemId negative (none runs)
        sequence.Apply([this, done = std::move(*after)]() { done((ram.shop_item & 0x80) != 0); }, "shop event over");
    }
    return true;
}

void PlayerActions::GainItem(const Room& room, std::size_t index, uint8_t item, std::function<void(bool used_up)> after)
{
    const ActionRules::GainItem& rules = data.rules->gain_item;
    GameState* state = room.state;
    sequence.Clear();
    started_sequence = true;
    TextRequest text;
    text.kind = TextRequest::Kind::GAIN_ITEM;
    text.item = item;
    text.entity = static_cast<int>(index);
    const auto print = [&](const std::optional<uint16_t>& id, const std::optional<uint16_t>& article) {
        TextRequest request = text;
        if (id)
        {
            request.string_id = *id;
        }
        else
        {
            request.article_index = article;
            ResolveFoundString(room, request);
        }
        sequence.Print(request);
    };
    // DisplayText's LoadTextboxGraphics opens the box before the first string; ClearTextbox closes it
    const int open_frames = ActionSequence::TEXT_OPEN_FRAMES;
    // GetRemainingItemAllowedCount (beq: none more allowed)
    int remaining = 1;
    if (state && item < state->inventory.Count())
    {
        remaining = state->inventory.Remaining(item);
    }
    else if (state)
    {
        Log(room, "gain item " + std::to_string(item), "A lifted item " + Hex(item) +
            " is past the inventory's items (the game reads past its table): taken as one more allowed");
    }
    const auto done = [this, after](bool used_up) {
        sequence.Apply([after, used_up]() { after(used_up); }, "item lifted");
    };
    if (remaining == 0)
    {
        sequence.OpenText(open_frames);
        print(rules.full, rules.full_article);
        sequence.CloseText();
        done((item & 0x80) != 0);
        return;
    }
    if (state && state->flags.IsSet(rules.intro_flag))
    {
        // The intro's two strings and a sleep, the item used up without being given
        sequence.OpenText(open_frames);
        print(rules.intro ? std::optional<uint16_t>((*rules.intro)[0]) : std::nullopt,
              rules.intro_article ? std::optional<uint16_t>((*rules.intro_article)[0]) : std::nullopt);
        print(rules.intro ? std::optional<uint16_t>((*rules.intro)[1]) : std::nullopt,
              rules.intro_article ? std::optional<uint16_t>((*rules.intro_article)[1]) : std::nullopt);
        sequence.Wait(rules.intro_sleep + 1); // Sleep(n): n + 1 VBlanks
        sequence.CloseText();
        done(true);
        return;
    }
    // The jingle, GetItem (a Life Stock's gains and the room's sold flag), the found and got
    // strings, RestoreBGM, the item used up, the box closed
    sequence.Sound(static_cast<uint8_t>(rules.jingle));
    const std::optional<uint16_t> sold_flag = room.graphics ? room.graphics->info.lifestock_flag : std::nullopt;
    sequence.Apply([state, item, sold_flag]() {
        if (state && item < state->inventory.Count())
        {
            GameRules::GiveItem(*state, item, sold_flag);
        }
    }, "get item");
    sequence.OpenText(open_frames);
    print(rules.found, rules.found_article);
    print(rules.got, rules.got_article);
    sequence.MusicWait(0);
    sequence.Apply([restore = room.restore_music]() {
        if (restore)
        {
            restore();
        }
    }, "restore music");
    sequence.CloseText();
    done(true);
}

bool PlayerActions::CheckOpenChest(const Room& room)
{
    SpriteList& bodies = *room.bodies;
    const ActionRules& rules = *data.rules;
    const int found = ChestInFront(bodies, rules);
    if (found < 0)
    {
        return false;
    }
    const auto index = static_cast<std::size_t>(found);
    const uint8_t contents = bodies[index].gold;
    if (contents & 0x80)
    {
        return false; // Opened (bmi.w _chNone)
    }
    // The press is taken (_chDone: clr.b g_Controller1State, the latch): the rest of the frame,
    // after the chest's, runs with no buttons
    ClearPad(room);
    sword_button_mask = BUTTONS_AC;
    sequence.Clear();
    GameState* state = room.state;
    RoomEntities* entities = room.entities;
    const auto& lid = rules.chest_lid;
    const int step_frames = lid.step_wait + 1; // Sleep(n): n + 1 VBlanks
    // The lid's frame (AnimationFrame, AC_FRAME_DIRTY), then LoadSprites and UpdateAnimTiles
    // (_chestAnimStep, playeractions.asm:1018-1027; _chOpenAnim, :952-957): the new frame shows from
    // the next VBlank, inside the Sleep or the flush, and the room's tiles step once each time
    const auto pose = [this, entities, index, load_sprites = room.load_sprites, update_anim_tiles = room.update_anim_tiles](uint8_t frame) {
        sequence.Apply([entities, index, frame, load_sprites, update_anim_tiles]() {
            if (entities && index - 1 < entities->GetEntities().size())
            {
                SpritePose pose = entities->GetEntities()[index - 1].pose;
                pose.frame = frame;
                entities->SetPose(index - 1, pose);
            }
            if (load_sprites)
            {
                load_sprites();
            }
            if (update_anim_tiles)
            {
                update_anim_tiles();
            }
        }, "lid");
    };
    const auto step = [&](uint8_t frame) {
        pose(frame);
        sequence.Wait(step_frames);
    };
    const auto size = [this, &bodies, index](uint8_t height, int z_end) {
        sequence.Apply([&bodies, index, height, z_end]() {
            SpriteBody& body = bodies[index];
            body.height = height;
            body.box.z_end = static_cast<uint16_t>(body.box.z_end + z_end);
        }, "lid size");
    };
    const auto open_chest = [this, state, &bodies, index, room_index = room.room, never = rules.chest.never_marked_room,
                             opened = rules.chest.opened]() {
        sequence.Apply([state, &bodies, index, room_index, never, opened]() {
            // OpenChest (openchest.asm): in the current room but one
            if (room_index == never)
            {
                return;
            }
            SpriteBody& body = bodies[index];
            body.gold = opened;
            if (state)
            {
                state->chests.Set(body.ai_state, true);
            }
        }, "open");
    };
    TextRequest text;
    text.kind = TextRequest::Kind::CHEST;
    text.entity = found - 1;
    const int open_frames = ActionSequence::TEXT_OPEN_FRAMES;
    if (contents == rules.chest.empty)
    {
        // _chEmpty: the empty lid, the textbox, OpenChest, the empty string, the close
        step(lid.empty[0]);
        step(lid.empty[1]);
        size(lid.empty_height, lid.empty_raise);
        sequence.OpenText(open_frames);
        open_chest();
        text.string_id = rules.chest_strings.empty;
        sequence.Print(text);
        sequence.CloseText();
        return true;
    }
    text.item = contents;
    // _chestOpenAnim, then SetUpTextbox
    step(lid.open[0]);
    step(lid.open[1]);
    size(lid.open_height, lid.open_raise);
    sequence.OpenText(open_frames);
    const auto found_string = [&](TextRequest& request, bool full) {
        const auto& strings = rules.chest_strings;
        if (full ? strings.full : strings.found)
        {
            request.string_id = full ? *strings.full : *strings.found;
        }
        else
        {
            request.article_index = full ? strings.full_article : strings.found_article;
            ResolveFoundString(room, request);
        }
    };
    const auto opened_lid = [&]() {
        // _chOpenAnim: the opened frame, then FlushDMACopyQueue's frame; then SetUpTextDisplay
        pose(lid.opened);
        sequence.Wait(1);
        sequence.CloseText();
    };
    const auto restore_music = [this, restore = room.restore_music]() {
        sequence.MusicWait(0);
        sequence.Apply([restore]() {
            if (restore)
            {
                restore();
            }
        }, "restore music");
    };
    const auto jingle = static_cast<uint8_t>(rules.chest.jingle);
    if (contents != rules.chest.life_stock && contents >= rules.chest.gold_first)
    {
        // Gold: AddGold before the text (saturating), OpenChest, the jingle, the string, RestoreBGM
        const std::size_t which = contents - rules.chest.gold_first;
        uint16_t amount = 0;
        if (which < rules.chest.gold_amounts.size())
        {
            amount = rules.chest.gold_amounts[which];
        }
        else
        {
            Log(room, "gold " + std::to_string(contents), "A chest's contents " + Hex(contents) +
                " read past GoldAmounts' four words in the game: given no gold");
        }
        sequence.Apply([state, amount]() {
            if (state)
            {
                GameRules::AddGold(*state, amount);
            }
        }, "add gold");
        open_chest();
        sequence.Sound(jingle);
        text.string_id = rules.chest_strings.gold;
        text.number = amount;
        sequence.Print(text);
        restore_music();
        opened_lid();
        return true;
    }
    if (contents != rules.chest.life_stock)
    {
        // An item: the bag full at exactly full_count (GetItemQtyAndMaxQty's d1)
        const int count = state ? state->inventory.Quantity(contents) : -1;
        if (count == rules.chest.full_count)
        {
            found_string(text, true);
            sequence.Print(text);
            sequence.CloseText();
            step(lid.close[0]);
            step(lid.close[1]);
            size(lid.close_height, -static_cast<int>(lid.close_lower));
            return true;
        }
    }
    // _chGive: OpenChest, the jingle, the found string, RestoreBGM, then GetItem or the Life Stock's
    // own gains (no sold flag)
    open_chest();
    sequence.Sound(jingle);
    found_string(text, false);
    sequence.Print(text);
    restore_music();
    if (contents == rules.chest.life_stock)
    {
        const GameRules::LifeStockGains gains{rules.chest.max_health_gain, rules.chest.health_gain};
        sequence.Apply([state, gains]() {
            if (state)
            {
                GameRules::GainLifeStock(*state, gains);
            }
        }, "life stock");
    }
    else
    {
        sequence.Apply([state, contents]() {
            if (state)
            {
                GameRules::GiveItem(*state, contents, std::nullopt);
            }
        }, "get item");
    }
    opened_lid();
    return true;
}

bool PlayerActions::CheckTalk(const Room& room)
{
    SpriteList& bodies = *room.bodies;
    const ActionRules& rules = *data.rules;
    // Not in the air (andi.b #$30: ACT_FALL, ACT_JUMP)
    if (room.player->GetState().action & (SpriteBody::ACT_FALL | SpriteBody::ACT_JUMP))
    {
        return false;
    }
    // The wall sign under the player first (Player_GroundType & $3F, by facing)
    constexpr uint8_t FLOOR_TYPE = 0x3F;
    const auto floor = static_cast<uint8_t>(room.player->GetState().ground & FLOOR_TYPE);
    if (const auto slot = SignSlot(rules.signs, floor, bodies[0].facing & SpriteBody::FACING_MASK))
    {
        SignTalk(room, *slot, floor);
        return true;
    }
    // Talkable, not hidden, the last in reach (clr.w d6: each match replaces the last); none, then
    // across a counter: the cell in front of the player's (_CounterOffsets: a6, the player's
    // HeightmapOffset, moved a cell by facing) a counter, the probe a cell further on (lsl.w #4,d3;
    // add.w d3,d2), again from the cell after it, for as long as they're counters
    const int facing = (bodies[0].facing & SpriteBody::FACING_MASK) >> 6;
    const auto talkable = [](const SpriteBody& body) {
        return (body.interact & IF_TALKABLE) && !(body.state_flags & SpriteBody::SF_HIDDEN);
    };
    int cell_x = bodies[0].cell_x;
    int cell_y = bodies[0].cell_y;
    uint16_t shift = 0;
    for (;;)
    {
        const int found = Probe(bodies, rules.probe, rules.probe.talk_reach, Choose::LAST, talkable, shift);
        if (found >= 0)
        {
            TalkStart(room, found);
            return true;
        }
        cell_x += CELL_DX[facing];
        cell_y += CELL_DY[facing];
        if (!room.cells || (room.cells(cell_x, cell_y) & FLOOR_TYPE_BITS) != rules.talk.counter_floor)
        {
            return false;
        }
        shift = static_cast<uint16_t>(shift + static_cast<uint16_t>(rules.probe.steps[static_cast<std::size_t>(facing)]) * 16);
    }
}

void PlayerActions::TalkStart(const Room& room, int body_index)
{
    SpriteList& bodies = *room.bodies;
    const auto index = static_cast<std::size_t>(body_index);
    const std::size_t entity = index - 1;
    talking_entity = body_index;
    const RoomGraphics* graphics = room.graphics;
    speaker_slot = graphics && entity < graphics->entities.size() ? static_cast<uint8_t>(graphics->entities[entity].dialogue) : 0;
    // The press is taken (_talkFinish: andi.b #CTRLBF_AC, the latch), whatever happens between
    // (but for a cutscene that abandons the talk: the pad, the latch and the meter as they were before)
    talk_mask_before = sword_button_mask;
    talk_charge_before = room.state ? room.state->transient.sword_charge : 0;
    talk_pad_before = room.player->FramePad();
    MaskAC(room);
    sword_button_mask = BUTTONS_AC;
    sequence.Clear();
    if (bodies[index].interact & SpriteBody::IF_NO_ROTATE)
    {
        // _talkNoFace: no turn, no frame for it
        PlayerTalk(room, body_index);
        return;
    }
    // Turned to face the player, in its talk pose (_setNpcTalkPose: AnimationIndex by facing,
    // frame 0, TS_HFLIP from facing bit 6), shown (LoadSprites, FlushDMACopyQueue: a frame); after
    // the talk, its facing back, and the same pose for it
    const uint8_t old_facing = bodies[index].facing;
    const uint8_t new_facing = static_cast<uint8_t>((bodies[0].facing & SpriteBody::FACING_MASK) ^ 0x80);
    RoomEntities* entities = room.entities;
    const ActionRules::Talk talk = data.rules->talk;
    const std::function<void()> load_sprites = room.load_sprites;
    const auto turn = [&bodies, entities, index, entity, talk, load_sprites](uint8_t facing) {
        bodies[index].facing = static_cast<uint8_t>((bodies[index].facing & ~SpriteBody::FACING_MASK) | (facing & SpriteBody::FACING_MASK));
        if (entities && entity < entities->GetEntities().size())
        {
            const bool se_sw = static_cast<uint8_t>(facing + 0x40) & 0x80;
            SpritePose pose;
            pose.animation = (se_sw ? talk.pose_se_sw : talk.pose_ne_nw) / 4u; // AnimationIndex, in longs
            pose.frame = 0;
            pose.hflip = facing & 0x40;
            entities->SetPose(entity, pose, facing);
        }
        // LoadSprites (playeractions.asm:733, :740): the sprites listed, the status icon's step
        if (load_sprites)
        {
            load_sprites();
        }
    };
    sequence.Apply([turn, new_facing]() { turn(new_facing); }, "turn");
    sequence.Wait(1);
    PlayerTalk(room, body_index);
    sequence.Apply([turn, old_facing]() { turn(old_facing); }, "turn back");
}

void PlayerActions::SignTalk(const Room& room, uint8_t slot, uint8_t floor)
{
    // _signTalk: g_currentSpeakerScriptID, PlayerTalk, _processPendingDialogue, then _talkFinish (the
    // pad's A and C only, the latch); no turn, no frame for one, g_TalkingSprite as it was
    speaker_slot = slot;
    talk_mask_before = sword_button_mask;
    talk_charge_before = room.state ? room.state->transient.sword_charge : 0;
    talk_pad_before = room.player->FramePad();
    MaskAC(room);
    sword_button_mask = BUTTONS_AC;
    sequence.Clear();
    PlayerTalk(room, 0, floor);
}

void PlayerActions::PlayerTalk(const Room& room, int body_index, std::optional<uint8_t> sign_floor)
{
    // g_PendingCutsceneAction: none ($FFFF), so _processPendingDialogue does nothing until a
    // script asks for an action. Pad 2's Down opens the debug menu only with DebugModeEnable 0
    // (every release's header has $FFFF): never.
    ram.pending_cutscene = 0xFFFF;
    const uint16_t original = room.state ? room.state->original_room : room.room;
    // GetDialogueForRoom by g_OriginalRoom: a failure is silent (DebugModeEnable isn't 0)
    std::optional<std::vector<uint16_t>> characters;
    if (data.characters)
    {
        characters = data.characters(original);
    }
    if (!characters)
    {
        Log(room, "talk room " + std::to_string(original), "Room " + std::to_string(original) +
            " has no characters (GetDialogueForRoom finds none): the talk says nothing");
        return;
    }
    talk_sfx = SpeakerSfx(room, speaker_slot);
    // GetSpeakerCharacter: the slot's character, through the runs; past them, silent too
    if (speaker_slot >= characters->size())
    {
        Log(room, "talk slot " + std::to_string(original) + ":" + std::to_string(speaker_slot),
            "Room " + std::to_string(original) + " has no character for dialogue slot " + std::to_string(speaker_slot) +
            ": the talk says nothing");
        return;
    }
    speaker = (*characters)[speaker_slot];
    RunCharacterScript(room, *speaker, body_index, sign_floor);
}

uint8_t PlayerActions::SpeakerSfx(const Room& room, uint8_t slot) const
{
    // GetSpeakerSfx: the voice cleared, then the type of the first talkable sprite with the slot,
    // hidden or not (GetSpeakerSpriteId), and its voice (SpriteIdToTalkSfx, 0 for none).
    // GetSpeakerSpriteId counts its slots (dbf, speakerlookup.asm:6-31) with no end test: it looks
    // past the list's end too
    uint8_t voice = 0;
    const RoomGraphics* graphics = room.graphics;
    const SpriteList& bodies = *room.bodies;
    for (std::size_t i = 1; graphics && i < bodies.size() && i - 1 < graphics->entities.size(); ++i)
    {
        if ((bodies[i].interact & IF_TALKABLE) && graphics->entities[i - 1].dialogue == slot)
        {
            if (data.types)
            {
                // (xf stage 3) Dialogue & $3FF: its low byte the live SpriteType (a swap_appearance's,
                // a retype's)
                const auto type = data.types->find(static_cast<uint16_t>((graphics->entities[i - 1].type & 0x300) | bodies[i].sprite_type));
                voice = type != data.types->end() ? type->second.talk_sfx : 0;
            }
            break;
        }
    }
    return voice;
}

void PlayerActions::RunCharacterScript(const Room& room, uint16_t character, int body_index, std::optional<uint8_t> sign_floor)
{
    const uint16_t original = room.state ? room.state->original_room : room.room;
    // CharacterScriptTable's entry (RunTextCmd), then _processPendingDialogue
    if (room.scripts)
    {
        ActionScripts::Speaker who;
        who.character = character;
        who.sfx = talk_sfx;
        who.slot = speaker_slot;
        who.entity = sign_floor ? -1 : body_index - 1;
        who.kind = sign_floor ? TextRequest::Kind::SIGN : TextRequest::Kind::TALK;
        std::string why;
        if (ActionScripts::Run run = room.scripts->Character(who, why))
        {
            sequence.Run(std::move(run), "character script");
            QueuePendingCutscene(room, sign_floor.has_value());
            return;
        }
        Log(room, "talk script " + std::to_string(character), "Character " + std::to_string(character) + "'s script (room " +
            std::to_string(original) + ") can't run (" + why + "): a placeholder text in its place");
    }
    // No script runs: in its place a text saying who speaks, in the textbox as a script's first
    // text opens it (SetUpTextbox), closed after it
    TextRequest text;
    text.kind = TextRequest::Kind::TALK;
    text.speaker = character;
    text.talk_sfx = talk_sfx;
    text.slot = speaker_slot;
    text.entity = body_index - 1;
    text.text = "{INSERT_SPEAKER_NAME}Character " + std::to_string(character) + " (slot " + std::to_string(speaker_slot) +
                "){NEWLINE}Room " + std::to_string(original) + ", entity " + std::to_string(body_index - 1) + "{WAIT_FOR_INPUT}";
    if (sign_floor)
    {
        // A wall sign's: no speaker's name (most sign scripts print none)
        text.kind = TextRequest::Kind::SIGN;
        text.text = "Sign " + std::to_string(speaker_slot) + " (floor " + Hex(*sign_floor) + ", room " + std::to_string(original) +
                    "): character " + std::to_string(character) + "{WAIT_FOR_INPUT}";
    }
    sequence.OpenText(ActionSequence::TEXT_OPEN_FRAMES);
    sequence.Print(std::move(text));
    sequence.CloseText();
}

void PlayerActions::QueuePendingCutscene(const Room& room, bool sign)
{
    // _processPendingDialogue (playeractions.asm:804-810): g_PendingCutsceneAction as the script
    // left it, negative none; else ProcessDialogueScriptAction, in the frames after the script's
    struct Pending
    {
        bool started = false;
        ActionScripts::Run run;
    };
    auto pending = std::make_shared<Pending>();
    const Room at = room;
    sequence.Run([this, pending, at, sign](const Joypad& live, ActionSequence::Frame& frame) {
        if (!pending->started)
        {
            pending->started = true;
            const uint16_t id = ram.pending_cutscene;
            if ((id & 0x8000) != 0 || !at.scripts)
            {
                return false;
            }
            std::string why;
            // An abandon (the cutscene's RTS past the talk) skips the rest: the talker's turn
            // back, _talkFinish's masks, and the frame's UpdateSwordCharge; the frame goes on at :32
            // with the pad unmasked (as :26 read it, unless the talk's texts have read it since:
            // RoomSession::TalkCutscene)
            pending->run = at.scripts->Cutscene(id, sign, [this, at]() {
                sequence.Clear();
                sword_button_mask = talk_mask_before;
                at.player->FramePad() = talk_pad_before;
                if (at.state)
                {
                    at.state->transient.sword_charge = talk_charge_before;
                }
            }, why);
            if (!pending->run)
            {
                Log(at, "talk cutscene " + std::to_string(id), "The talk's queued cutscene action " + std::to_string(id) +
                    " doesn't run (" + why + ")");
                return false;
            }
        }
        return pending->run(live, frame);
    }, "pending cutscene");
}

void PlayerActions::ResolveFoundString(const Room& room, TextRequest& request)
{
    if (request.string_id || !request.article_index || !request.item || !room.scripts)
    {
        return;
    }
    request.string_id = room.scripts->FoundString(*request.article_index, *request.item);
}

void PlayerActions::OnRoomLoad(bool keep_running)
{
    // InitPlayerForRoom: g_CarryPhase and g_CarriedEntity cleared; the latch, the swing's frame
    // and the rest kept
    carry_phase = 0;
    carried.reset();
    talking_entity.reset();
    if (keep_running)
    {
        sequence.DropQueued();
    }
    else
    {
        sequence.Clear();
    }
    sounds.clear();
    word_writes.clear();
    started_sequence = false;
}

void PlayerActions::OnEnter()
{
    OnRoomLoad();
    swing_frame = 0;
    throw_behaviour = 0;
    speaker.reset();
    speaker_slot = 0;
    talk_sfx = 0;
    ram.pending_cutscene = 0;
}
