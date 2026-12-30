#ifndef _ENEMY_DAMAGE_H_
#define _ENEMY_DAMAGE_H_

#include "../GameRandom.h"
#include "../SpriteCollision.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

struct ActionRules;
struct CombatRules;
class FlagSet;
struct GameState;

// The enemies' side of combat (CB7): the sword's sweep at :33 (HandleAttack, combat.asm:5-384, with
// CalculatePlayerDamageOutput, StartEnemyHitstun and MarkEnemyDead), the deaths at :34
// (ProcessDeadEnemies, :610-783: the duel's scripted death, the sacred trees, the permanent ones'
// respawn, the drop roll, the item box or money bag, Mummy 3's revive), a thrown object's hit
// (EB_ThrownObject's _toHitEnemy, spritebehaviours.asm:642-680) and a drop's pick-up and timer
// (EB_Loot, :1324-1442), on the bodies, by the archive's values (entities/combat.yaml's
// player_attack, sweep, charged, enemy_death and loot; player_actions.yaml's thrown.hit_knockback,
// hit_sound and loot). The game keeps the sweep's box, its z and its slot count in registers that
// the routines it calls clobber (the register model: Sweep's d1-d7, as the game has them; see
// docs/assets_format.md's combat.yaml), and the deaths' slot count in d7 (ProcessDeadEnemies),
// which the drop roll, the box scan and SetSacredTreeCutFlag leave: both are followed exactly.
//
// The sprite table is the game's for up to 15 entities; a room of more (the engine places them all)
// has every one looked at: the loops' counts start at the room's (max(15, n) - 1, the game's 14 at
// most 15), then go as the game's registers leave them.
namespace combat
{
    struct EnemyDamageRules
    {
        // CalculatePlayerDamageOutput: (Player_MaxHealth >> max_health_shift) - Defence, at least
        // minimum, + (base >> 8) * Random(spread); charged, * boost[g_ChargedSword - 1] / $100
        uint8_t max_health_shift = 0;
        uint16_t minimum = 0;
        uint16_t spread = 0;
        std::array<uint16_t, 4> boost{};
        // HandleAttack: the box (_AttackBoxWide, which _CheckFullCharge loads for every swing: the
        // one-sided boxes are never used): forward, side 1, side 2, near; the z reach; the clink's
        // flag and sound; the knockback scripts by the player's facing (NE, SE, SW, NW: the archive
        // lists them NW, NE, SW, SE); GhostGen's and Gola's own; the hit sound
        std::array<uint16_t, 4> box{};
        uint16_t z_reach = 0;
        uint16_t clink_flag = 0;
        uint8_t clink_sound = 0;
        std::array<uint16_t, 4> knockback{};
        uint8_t ghost_graphic = 0;
        uint16_t ghost_behaviour = 0;
        uint8_t gola_graphic = 0;
        uint16_t gola_behaviour = 0;
        uint8_t hit_sound = 0;
        // The charged swing: the swing frame it releases at; the Ice Sword's projectile and the Gaia
        // Sword's (and the Statue of Gaia's) quake, which replace the sweep that frame; the hit
        // effects' swords and their RenderFlags bits (StartEnemyHitstun)
        uint8_t release_frame = 0;
        uint8_t projectile_sword = 0;
        uint8_t quake_sword = 0;
        uint8_t statue_sword = 0;
        std::array<uint8_t, 3> effect_swords{};
        std::array<uint8_t, 3> effect_bits{};
        // (CB11) _SpawnChargeProjectile: the step from the player's X:Y word (X's byte +- x_step >> 8
        // SE/NW, Y's -+ y_step NE/SW), z above theirs, its type (d2), TileSource, script and speed;
        // EB_ProjectileHitEnemies' hitstun script and sound. _ScreenQuakeAttack's knockback script
        // and the room that quakes whatever it hits (ROOM_LAVA_STATUE)
        uint16_t projectile_x = 0;
        uint8_t projectile_y = 0;
        uint16_t projectile_z = 0;
        uint8_t projectile_type = 0;
        uint16_t projectile_tiles = 0;
        uint16_t projectile_behaviour = 0;
        uint8_t projectile_speed = 0;
        uint16_t projectile_hitstun = 0;
        uint8_t projectile_hit_sound = 0;
        uint16_t quake_knockback = 0;
        uint16_t quake_room = 0;
        // ProcessDeadEnemies: the duel's flag byte (tst.b; bmi: its bit 7) and the flag its scripted
        // death sets; the flag that cuts the sacred trees, whose sprite SetSacredTreeCutFlag counts;
        // the respawn's health; the death sound; Mummy 3 (SpriteType revive_type): Random(revive_range)
        // at least revive_below revives it, by the AICounter stages
        uint16_t duel_flag_byte = 0;
        uint16_t scripted_flag = 0;
        uint16_t tree_flag = 0;
        uint8_t tree_graphic = 0;
        uint16_t respawn_health = 0;
        uint8_t death_sound = 0;
        uint8_t revive_type = 0;
        uint16_t revive_range = 0;
        uint16_t revive_below = 0;
        std::array<uint8_t, 6> revive_stages{};
        // The drop: the item box's and the money bag's graphic and Dialogue; the BehavParam word
        // (BHV_LOOT); the corpse's height test, z, size and height; EB_Loot's reach, sounds, the
        // gold an enemy holds at most, the blink, its mask, the fast blink, the expiry
        uint8_t item_box_graphic = 0;
        uint16_t item_box_dialogue = 0;
        uint8_t moneybag_graphic = 0;
        uint16_t moneybag_dialogue = 0;
        uint16_t loot_word = 0;
        uint8_t tall_height = 0;
        uint16_t drop_z = 0;
        uint8_t drop_size = 0;
        uint8_t drop_height = 0;
        uint16_t reach = 0;
        uint8_t item_sound = 0;
        uint8_t gold_sound = 0;
        uint8_t gold_cap = 0;
        uint16_t blink = 0;
        uint8_t blink_mask = 0;
        uint16_t fast_blink = 0;
        uint16_t expire = 0;
        // EB_ThrownObject's hit (player_actions.yaml's thrown): the knockback's base (+ the object's
        // facing, 0-3) and the hit sound
        uint8_t thrown_knockback = 0;
        uint8_t thrown_sound = 0;
        // EB_Loot's found string: by id, or (DE) GetItemFoundString's index
        std::optional<uint16_t> found;
        std::optional<uint16_t> found_article;
    };
    // The rules from the archive's values. Throws std::runtime_error, saying why, for what the
    // engine can't run: a sound past a byte (the engine's sound queue holds bytes).
    EnemyDamageRules MakeEnemyDamageRules(const CombatRules& combat, const ActionRules& actions);

    // Player_Action's bits (actions.inc): the attack's (ACT_ATTACK_MASK) and its values, and the
    // take-damage bit StartEnemyHitstun sets (ACTBH_DAMAGE)
    constexpr uint16_t ACT_ATTACK_MASK = 0x0700;
    constexpr uint16_t ACT_ATTACK2 = 0x0200;
    constexpr uint16_t ACT_ATTACK3 = 0x0300;
    constexpr uint16_t ACT_ATTACK4 = 0x0400;
    constexpr uint16_t ACT_ATTACK5 = 0x0500;
    constexpr uint16_t ACT_HIT = 0x2000;

    // What the routines reach in the sprite table that SpriteBody doesn't keep: an entity's type
    // (Dialogue), InitInteractFlags, its script (LoadSpriteBehaviour, BehavParam:BehavCmd), its
    // B routine, and its drawing. slot: the sprite table's (bodies' index: 1 for the first entity).
    class EnemySlots
    {
    public:
        virtual ~EnemySlots() = default;
        // SpriteType: Dialogue's low byte
        virtual uint8_t SpriteType(std::size_t slot) const = 0;
        // move.w #n,Dialogue(a5): the corpse's new type
        virtual void SetDialogue(std::size_t slot, uint16_t dialogue) = 0;
        // InitInteractFlags' IF_HOSTILE (which RunEnemyAI reads each tick)
        virtual void SetInitHostile(std::size_t slot, bool hostile) = 0;
        // LoadSpriteBehaviour with BehaviourLUTIndex = index (loadspritebehaviour.asm:38-57): the
        // script's offset (d1: the sum of the lengths before it) and, for an index past 0, the length
        // byte of the script before it (d2; 0 leaves d2)
        struct Load
        {
            uint32_t offset = 0;
            std::optional<uint8_t> length;
        };
        virtual Load LoadBehaviour(std::size_t slot, uint16_t index) = 0;
        // BehavParam:BehavCmd written (clr.w; move.w #BHV_LOOT)
        virtual void SetBehaviourWord(std::size_t slot, uint16_t word) = 0;
        // RunEnemyAI_B (_MummyRevive's last stage)
        virtual void RunEnemyAiB(std::size_t slot) = 0;
        // _dropCommon's drawing: AC_FRAME_DIRTY, the palette line TS_PAL_HI selects, AnimationIndex
        // and AnimationFrame 0, AnimFlags by its new graphic (LookupSpriteAnimFlags), IF_NO_ROTATE
        virtual void BecameLoot(std::size_t slot) = 0;
        // (CB11) _SpawnChargeProjectile's FindFreeSpriteSlot and InitSpawnedSprite: the slot it
        // took, none (carry) if all are taken. Without one (the default), none.
        struct ChargeProjectile
        {
            uint8_t cell_x = 0;     // Its X:Y word's bytes
            uint8_t cell_y = 0;
            uint8_t facing = 0;     // RotationAndSize: the player's facing bits alone
            uint16_t z = 0;
            uint8_t sub_x = 0;      // SubX:SubY, the player's
            uint8_t sub_y = 0;
            uint8_t type = 0;       // d2: SpriteType
            uint16_t tiles = 0;     // TileSource
            uint16_t behaviour = 0; // BehaviourLUTIndex
            uint8_t speed = 0;
        };
        virtual std::optional<std::size_t> SpawnChargeProjectile(const ChargeProjectile& spawn)
        {
            (void)spawn;
            return std::nullopt;
        }
    };

    // CalculatePlayerDamageOutput (combat.asm:889-919): one random number drawn; the charged boost's
    // divu, past a word, leaves the product's low word (the 68000's overflow)
    uint16_t PlayerDamageOutput(uint16_t defence, uint16_t player_max_health, uint8_t charged_sword, const EnemyDamageRules& rules,
                                GameRandom& random);
    // StartEnemyHitstun (:391-419): QueuedAction's take-damage bit, AIState 0, IF_HURT, the hit
    // effect bits by the charged sword
    void StartEnemyHitstun(SpriteBody& body, uint8_t charged_sword, const EnemyDamageRules& rules);
    // MarkEnemyDead (:516-531): no longer hostile, BehavParam 0, CF_DIED, AICounter 0; Mummy 3 rolls
    // its revive (d6 = revive_range, d7 = the roll: written back for the sweep's registers)
    void MarkEnemyDead(SpriteList& bodies, std::size_t slot, EnemySlots& slots, const EnemyDamageRules& rules, GameRandom& random,
                       uint16_t& d6, uint16_t& d7);

    // (CB11) AnyHostileEnemies and HostileEnemiesPresent (combat.asm:420-455, :582-612): from
    // Sprite1 (d7 = 14, or the room's entities' less one past them), a sprite hostile and not hurt
    // that isn't a permanent one (drop chance 1, no gold); parked ones passed over, the list's end
    // ends it (the Statue of Gaia's test, the charged projectile's)
    bool AnyHostileEnemies(const SpriteList& bodies);

    // HandleAttack's input and RAM besides the bodies: g_ChargedSword and g_GaiaAttackQueued (read
    // and written), g_SwordSwingFrame, Player_Action and Player_MaxHealth; the flags (g_Flags: $143
    // set), none for none
    struct AttackRam
    {
        uint8_t charged_sword = 0;
        uint8_t gaia_attack_queued = 0;
        uint8_t swing_frame = 0;
        uint16_t player_action = 0;
        uint16_t player_max_health = 0;
        FlagSet* flags = nullptr;
        // (CB11) g_CurrentRoom; and by slot (bodies' index), whether ScreenX:ScreenY isn't 0: what
        // the last LoadSprites projected into the game's window (ProjectSpriteToScreen). None: no
        // sprite is on the screen.
        uint16_t room = 0;
        const std::vector<bool>* on_screen = nullptr;
    };
    struct AttackOutcome
    {
        enum class Kind : uint8_t
        {
            NONE,       // Not swinging (or below ACT_ATTACK2)
            SWEEP,      // The sweep ran
            PROJECTILE, // The charged Ice Sword's projectile instead (_SpawnChargeProjectile)
            QUAKE,      // The Gaia Sword's or the Statue of Gaia's quake instead (_ScreenQuakeAttack)
        };
        // PROJECTILE: the slot it spawned in (none: no hostile enemy, or no free slot)
        std::optional<std::size_t> spawned;
        // QUAKE: GaiaEffect follows (the quake room, or a sprite marked); the slots it marked
        // (_quakeMark: the hit, the killed, and those off the screen or invincible, untouched)
        bool gaia_effect = false;
        std::vector<std::size_t> marked;
        Kind kind = Kind::NONE;
        std::vector<uint8_t> sounds; // trap #0's, in order
        // The slots hit (surviving), killed (MarkEnemyDead) and clinked (invincible), in order
        std::vector<std::size_t> hit;
        std::vector<std::size_t> killed;
        std::vector<std::size_t> clinked;
        // The registers' low words as the sweep ended (the register model: d1-d4 the box, d6 the z,
        // d7 the count; d0 and d5 not kept)
        std::array<uint16_t, 8> d{};
    };
    // HandleAttack (:5-384) from its bclr of g_GaiaAttackQueued (the actions' clear before it is
    // ClearSpriteActions'), with the charged Ice Sword's projectile (_SpawnChargeProjectile:
    // HostileEnemiesPresent, then the slots' spawn) and the quake's pass (_ScreenQuakeAttack: each
    // hostile, not hurt, not permanent sprite on the screen and not invincible takes the damage, the
    // knockback or MarkEnemyDead). GaiaEffect, which the quake then runs, is the caller's
    // (AttackOutcome::gaia_effect: combat::QuakeEffect).
    AttackOutcome HandleAttack(SpriteList& bodies, EnemySlots& slots, const EnemyDamageRules& rules, AttackRam& ram, GameRandom& random);

    // What ProcessDeadEnemies reads besides the bodies: the game state (flags, the inventory's
    // remaining counts: none, no flag set and every item allowed), the room's sacred tree flags
    // (flags.sacred_trees, in order), the heightmap and rules CalcSpriteHitbox needs
    struct DeathRam
    {
        GameState* state = nullptr;
        const std::vector<uint16_t>* sacred_trees = nullptr;
        const HeightmapCells* heightmap = nullptr;
        const CollisionRules* collision = nullptr;
    };
    struct DeathOutcome
    {
        enum class Kind : uint8_t
        {
            SCRIPTED,  // The duel's: no longer hostile, scripted_flag set
            TREE_CUT,  // A permanent one with tree_flag: its cut flag set (or none), hidden
            RESPAWN,   // A permanent one without: hostile again, respawn_health
            ITEM_BOX,  // The drop roll's item
            MONEYBAG,  // Its gold
            HIDDEN,    // No gold: hidden
            REVIVING,  // Mummy 3's revive, a stage on
            REVIVED,   // Its last: hostile at MaxHealth, RunEnemyAI_B
        };
        struct Death
        {
            std::size_t slot = 0;
            Kind kind = Kind::HIDDEN;
        };
        std::vector<Death> deaths;
        std::vector<uint8_t> sounds;
        uint16_t d7 = 0; // as the loop ended
    };
    DeathOutcome ProcessDeadEnemies(SpriteList& bodies, EnemySlots& slots, const EnemyDamageRules& rules, const DeathRam& ram,
                                    GameRandom& random);

    // EB_ThrownObject's _toHitEnemy (spritebehaviours.asm:642-680), for a thrown object (slot
    // object) stopped by sprite struck: one hostile, not hurt, not invincible and not a permanent
    // one (drop chance 1, no gold) takes the knockback (the object's facing + thrown_knockback,
    // LoadSpriteBehaviour), IF_NO_DRAW toggled if it is before the object in the table, then the
    // damage, and StartEnemyHitstun and the hit sound, or MarkEnemyDead. False if it isn't struck.
    bool ThrownObjectHit(SpriteList& bodies, std::size_t object, std::size_t struck, EnemySlots& slots, const EnemyDamageRules& rules,
                         uint8_t charged_sword, uint16_t player_max_health, GameRandom& random, std::vector<uint8_t>& sounds);

    // (CB11) EB_ProjectileHitEnemies' hit (spritebehaviours.asm:2066-2096): the projectile hidden
    // (the caller's, before this), then sprite struck (the step's, if a sprite stopped it) that is
    // not invincible and hostile, not hurt (permanent or not) takes the damage, by g_ChargedSword
    // as it is now, and StartEnemyHitstun with the hitstun script and the hit sound, or
    // MarkEnemyDead. False if it isn't struck.
    bool ProjectileHit(SpriteList& bodies, std::size_t struck, EnemySlots& slots, const EnemyDamageRules& rules, uint8_t charged_sword,
                       uint16_t player_max_health, GameRandom& random, std::vector<uint8_t>& sounds);

    // EB_Loot (spritebehaviours.asm:1324-1442) for slot self, AnimCtrl's AC_FRAME_DIRTY as the
    // tick sees it: what happened. The bodies' part is done (the timer, the blink, an enemy's gold,
    // the despawn but for the player's item, whose text comes first); the player's gold and item,
    // and the text, are the caller's.
    struct LootOutcome
    {
        enum class Kind : uint8_t
        {
            WAIT,        // AnimCtrl's frame mark: nothing
            TICK,        // Nobody took it: the timer on, the blink
            EXPIRED,     // The timer at expire: despawned
            GOLD_PLAYER, // The player takes its gold (AddGold: the caller's); despawned
            GOLD_ENEMY,  // A hostile takes its gold (saturating at gold_cap); despawned
            ITEM_PLAYER, // The player takes its item (GetItem, the found text, then the despawn: the caller's)
            ITEM_ENEMY,  // A hostile touches it: despawned
        };
        Kind kind = Kind::TICK;
        std::size_t picker = 0;
        uint8_t gold = 0;
        uint8_t item = 0;
        std::vector<uint8_t> sounds;
    };
    LootOutcome EbLoot(SpriteList& bodies, std::size_t self, bool frame_dirty, const EnemyDamageRules& rules);
}

#endif // _ENEMY_DAMAGE_H_
