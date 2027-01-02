#ifndef _ACTION_RULES_H_
#define _ACTION_RULES_H_

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace YAML
{
class Node;
}

// What the player's action button routines keep in their code, from entities/player_actions.yaml
// (liblandstalker's SpriteData::GetPlayerActionRulesYaml), read per release by code shape: the
// probes' geometry (_interactScanInit, CheckPickUpEntity, CheckOpenChest, CheckTalk,
// playeractions.asm), the chests' contents, strings, lid and gains (CheckOpenChest, OpenChest,
// the chest refill as a room loads), the talk pose and counter floor (CheckTalk) and its wall signs,
// the sword's swing, wall check, priming and cost (SwordSwing, _swingAdvance, _swordWallCheck,
// ProcessActionButton), its charge's rates (IncrementSwordCharge) and the attack poses
// (PlayerAttack), and whether a textbox waits for the block copies (ClearTextboxTiles).
// PlayerActions runs them.
struct ActionRules
{
    struct Probe
    {
        // _InteractOffsets' step, by facing (NE, SE, SW, NW): the probe looks at the player's
        // front edge + step, then + 2 steps (and on for talk), one cell row a step
        std::array<int16_t, 4> steps{};
        int inset = 0;      // The lateral overlap is tested inset by this (addq/subq #3)
        int reach = 0;      // How many steps the pick-up and chest probes look (read-only: 2)
        int talk_reach = 0; // And the talk probe (read-only: 4)
    } probe;
    struct Talk
    {
        uint8_t counter_floor = 0; // The floor type the talk probe crosses (FLOOR_COUNTER)
        uint8_t pose_ne_nw = 0;    // The NPC's talk pose by its new facing (_setNpcTalkPose)
        uint8_t pose_se_sw = 0;
    } talk;
    struct Chest
    {
        uint8_t graphic = 0;          // SpriteB_Chest: the probe's chest sprite
        uint8_t opened = 0;           // The contents OpenChest leaves (any with bit 7 set: opened)
        uint8_t empty = 0;            // The empty chest's contents ($3F)
        uint8_t life_stock = 0;       // The Life Stock's ($3E): no full test, its own gains
        uint16_t max_health_gain = 0; // CheckOpenChest's own AddToMaxHealth and AddHealth
        uint16_t health_gain = 0;
        uint8_t gold_first = 0;       // Contents from this on are gold: gold_amounts by contents - gold_first
        std::vector<uint16_t> gold_amounts;
        uint8_t full_count = 0;       // An item held this many times (exactly) won't fit
        uint16_t jingle = 0;          // The found jingle (trap #0's word)
        uint16_t never_marked_room = 0; // OpenChest marks no chest opened in this room
        uint16_t refill_room = 0;       // This room's opened chests close again as it loads
    } chest;
    struct ChestStrings
    {
        // The found and full strings by id, or (DE) GetItemFoundString's index by the item's
        // article: one or the other
        std::optional<uint16_t> found;
        std::optional<uint16_t> full;
        std::optional<uint16_t> found_article;
        std::optional<uint16_t> full_article;
        uint16_t empty = 0;
        uint16_t gold = 0;
    } chest_strings;
    struct ChestLid
    {
        // The lid's frames: opening (two Sleep steps), opened (with the flush after the text),
        // an empty chest's two steps, closing a full one's two; each step lasts step_wait + 1
        // frames (Sleep(n) waits n + 1 VBlanks)
        std::array<uint8_t, 2> open{};
        uint8_t opened = 0;
        std::array<uint8_t, 2> empty{};
        std::array<uint8_t, 2> close{};
        uint16_t step_wait = 0;
        uint8_t open_height = 0;  // Height once open, and how far HitBoxZEnd rises
        uint8_t open_raise = 0;
        uint8_t empty_height = 0;
        uint8_t empty_raise = 0;
        uint8_t close_height = 0; // Height once closed again, and how far HitBoxZEnd falls
        uint8_t close_lower = 0;
    } chest_lid;
    struct Signs
    {
        // CheckTalk's wall signs (_signBankA, _signBankB), looked for first: the floor type of the
        // player's cell (& $3F) in one of two ranges, first to last (unsigned bytes: cmpi.b, bcs and
        // bls). The types before split need the player facing NE (andi.b #$C0 / bne), those from
        // split on facing `facing` (cmpi.b); the wrong facing goes on to the second range (from the
        // first) or to the scan for a talker. The slot is ((type - base) & slot_mask), the second
        // range's plus offset (addq.b; the first's has none), in a byte.
        std::array<uint8_t, 2> first{};
        std::array<uint8_t, 2> split{};
        std::array<uint8_t, 2> last{};
        std::array<uint8_t, 2> base{};
        uint8_t slot_mask = 0;
        uint8_t offset = 0;
        uint8_t facing = 0;
    } signs;
    struct Sword
    {
        // SwordSwing: g_SwordSwingFrame's first value; _swingAdvance: ACT_ATTACK2, 3 and 4 from
        // these frames on (and _swordWallCheck from attack2's), the swing over at end (unsigned
        // bytes, cmpi.b / bcs); the wall check's box grown by wall_reach
        uint8_t start = 0;
        uint8_t attack2 = 0;
        uint8_t attack3 = 0;
        uint8_t attack4 = 0;
        uint8_t end = 0;
        uint16_t wall_reach = 0;
        uint16_t swing_sound = 0; // SND_SwordSwing, as the swing starts
        uint16_t clink_sound = 0; // SND_SwordHit, as the wall check stops it
        uint16_t cost = 0;        // ProcessActionButton's DecreaseSwordCharge after a swing
        // The charge's priming: with the meter at prime_at or more, the equipped sword if it is one
        // of primes, else prime_default; else none (0). Rewritten every swing.
        uint16_t prime_at = 0;
        std::array<uint8_t, 3> primes{};
        uint8_t prime_default = 0;
    } sword;
    struct SwordCharge
    {
        // IncrementSwordCharge's rate a frame: statue_rate while the Golden Statue's timer runs
        // (which counts it down), else ring_rates of the first of rings worn, else base_rate
        uint16_t statue_rate = 0;
        std::array<uint8_t, 2> rings{};
        std::array<uint16_t, 2> ring_rates{};
        uint16_t base_rate = 0;
    } sword_charge;
    struct SwordPose
    {
        // PlayerAttack (playeranim.asm): the attack's animation facing away from the camera (NE, NW
        // mirrored) and towards it (SW, SE mirrored), and ACT_ATTACK2, 3 and 4's frames (ACT_ATTACK1's
        // is 0)
        uint16_t away = 0;
        uint16_t towards = 0;
        std::array<uint16_t, 3> frames{};
    } sword_pose;
    struct Carry
    {
        // CheckPickUpEntity's grab and _carryUpdate's phase machine (g_CarryPhase): the grab
        // starts it at start; the object is grabbed (SF_GRABBED, crouch) at grab, lifted
        // lift_height above the player's feet (no gravity) at lift, carried (SF_CARRIED) from
        // carried, and the phase rests at hold - 1 (subq) while held. The throw is released at
        // release, the carry over at end. HandleJump refuses a jump and CheckForMenuOpen the menu
        // while 0 < phase < held (the menu also at any phase but 0 and held).
        uint8_t start = 0;
        uint8_t grab = 0;
        uint8_t lift = 0;
        uint16_t lift_height = 0;
        uint8_t carried = 0;
        uint8_t hold = 0;
        uint8_t held = 0;
        uint8_t release = 0;
        uint8_t end = 0;
        uint16_t grab_sound = 0;   // SND_JumpLand, as the object is grabbed
        uint16_t drop_sound = 0;   // SND_NigelDropObj1, as it's put down (unless silent_flag)
        uint8_t throw_sound = 0;   // SND_Throw, as it's released
        uint16_t silent_flag = 0;  // FLAG_INTRO_IN_PROGRESS: a put-down makes no sound
        uint16_t put_down_step = 0;  // _placeCarriedFwd moves the object this far forward,
        uint8_t put_down_raise = 0;  // raised this much while it's validated
        uint8_t delay = 0;           // PUTDOWNPHASE_DELAY: a slide's phase on a platform coming at the player
        // The throw first validates the object throw_raise higher (FIX_COLL_2: US, EUR, DE, FR;
        // read-only which form the code has)
        bool checks_headroom = false;
        std::optional<uint16_t> throw_raise;
        uint8_t keeps_facing_graphic = 0; // UpdateCarriedSpritePos keeps this sprite's own facing
    } carry;
    struct CarryCommands
    {
        // The behaviour commands the carry's code puts an object on (read-only: their bytes in
        // the behaviour table)
        uint8_t thrown = 0;
        uint8_t put_down = 0;
        uint8_t item = 0;
        uint8_t thrown_item = 0;
        uint8_t put_down_item = 0;
        uint8_t special_animation = 0;
    } carry_commands;
    struct Thrown
    {
        // EB_ThrownObject: its speed by phase (ThrowSpeedTable); a throw with a direction starts
        // at aimed, a drop at 0. It rides the player's jump while its phase is below ride or from
        // aimed to aimed_ride_end; the drop settles from drop_settle and ends at drop_end, the
        // aimed throw from aimed_settle and at aimed_end. Blocked, it plays block_sound, and one
        // whose sprite is break_graphic breaks.
        std::vector<uint8_t> speeds;
        uint8_t aimed = 0;
        uint8_t ride = 0;
        uint8_t aimed_ride_end = 0;
        uint8_t drop_settle = 0;
        uint8_t drop_end = 0;
        uint8_t aimed_settle = 0;
        uint8_t aimed_end = 0;
        uint16_t block_sound = 0;
        uint8_t break_graphic = 0;
        // A struck enemy (a sprite blocker, hostile, not hurt, not invincible, not permanent):
        // its BehaviourLUTIndex the object's facing (0-3) + hit_knockback; hit_sound if it lives
        uint8_t hit_knockback = 0;
        uint16_t hit_sound = 0;
    } thrown;
    struct Item
    {
        // EB_Item: a carried item fires as the player's previous action has all of pose; a
        // consumed one lowers the player's head by consumed_head; one put down on counter_floor
        // fires
        uint8_t pose = 0;
        uint16_t consumed_head = 0;
        uint8_t counter_floor = 0;
    } item;
    struct SpecialAnimation
    {
        // EB_SpecialAnimation (a vase breaking): sound and animation's frame 0 at once, frame_1 at
        // frame_1_at, frame_2 and its height down by shrink at frame_2_at, then flickering until
        // hidden at hide_at
        uint16_t sound = 0;
        uint16_t animation = 0;
        uint8_t frame_1_at = 0;
        uint16_t frame_1 = 0;
        uint8_t frame_2_at = 0;
        uint16_t frame_2 = 0;
        uint16_t shrink = 0;
        uint8_t hide_at = 0;
    } special_animation;
    struct GainItem
    {
        // GainItem (a lifted item outside a shop): strings by id, or (FR, DE) GetItemFoundString's
        // index by the item's article, one or the other: full (no room); intro, and a sleep of
        // intro_sleep, while intro_flag is set (not given); else jingle, then found and got
        std::optional<uint16_t> full;
        std::optional<std::array<uint16_t, 2>> intro;
        std::optional<uint16_t> found;
        std::optional<uint16_t> got;
        std::optional<uint16_t> full_article;
        std::optional<std::array<uint16_t, 2>> intro_article;
        std::optional<uint16_t> found_article;
        std::optional<uint16_t> got_article;
        uint16_t intro_flag = 0;
        uint16_t intro_sleep = 0;
        uint16_t jingle = 0;
    } gain_item;
    struct Loot
    {
        // EB_Loot: the string the player's pick-up of a dropped item prints (g_CurrentTextItem
        // the item), by id, or (DE) GetItemFoundString's index by the item's article: one or the
        // other
        std::optional<uint16_t> found;
        std::optional<uint16_t> found_article;
    } loot;
    struct Shop
    {
        // CheckShopEnter and CheckShopExit (shopentry.asm), the code's structure: a door's warp
        // (DoorWarp's floor types) runs a shop's farewell, or (carrying) steal, as it leaves an
        // is_shop room facing SE or SW, and its welcome as it enters one facing NE or NW
        bool door_events = false;
        // CheckShopExit: the player's action bits (Player_Action's low byte) all of which make the
        // leaving a steal (carrying)
        uint8_t steal_pose = 0;
        // HandleFloorStairs: the room whose stairs run the farewell before their warp (the
        // Mercator Wholesaler's)
        uint16_t stairs_farewell_room = 0;
        // GetItemShopSellPrice: price * modifier >> price_shift, the record's Life Stock modifier
        // for this item, its item modifier for the others; the price is the properties' of the
        // item id & item_mask (GetItemProperties)
        uint16_t lifestock = 0;
        uint8_t price_shift = 0;
        uint16_t item_mask = 0;
    } shop;
    struct RoomChange
    {
        // CheckBell (floortypes.asm), the end of every room change but the warp pads' and Nole's: the
        // item (the Bell) that, once carried, chimes for a Life Stock in the room (RoomSession::CheckBell)
        uint8_t bell_item = 0;
    } room_change;
    struct Sprite
    {
        // UpdatePlayerSprite (playeranim.asm): the player's frames run (UpdatePlayerSpriteFrame) only
        // while its SpriteGraphic is this (SpriteB_Nigel); in any other form UpdateSpriteFrame's
        uint8_t own_graphic = 0;
        // UpdateSpriteFrame (spriteanimation.asm), read-only: a hurt sprite's IF_NO_DRAW flips each
        // frame unless its RenderFlags & this (the hit effect bits) is set
        uint8_t hurt_flicker_mask = 0;
    } sprite;
    struct Text
    {
        // ClearTextboxTiles waits a frame while block copies are queued (read-only: not in JP,
        // US_BETA)
        bool waits_for_block_copies = false;
    } text;
};

// The rules in a parsed player_actions.yaml. Throws, naming where and what, unless it holds every
// section and key once (a release's own keys, found or found_article and full or full_article,
// either), nothing else, and numbers each key's operand can hold.
ActionRules ParseActionRules(const YAML::Node& root, const std::string& where);

#endif // _ACTION_RULES_H_
