#ifndef _PLAYER_ACTIONS_H_
#define _PLAYER_ACTIONS_H_

#include "ActionRules.h"
#include "ActionSequence.h"
#include "EntityBehaviours.h"
#include "EntityTypes.h"
#include "ShopRecord.h"
#include "SpriteCollision.h"
#include "dialogue/ScriptRunner.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

class Player;
class RoomEntities;
struct GameState;
struct RoomGraphics;

// The action button (ProcessActionButton, playeractions.asm:7-56, GameLoop's :31): the latch
// (g_SwordButtonMask), the masks on the frame's pad, the carry (_carryUpdate: picking up, holding,
// putting down and throwing, g_CarryPhase), and the probes in front of the player: pick up
// (CheckPickUpEntity, which starts the carry), open a chest
// (CheckOpenChest), talk (CheckTalk: a wall sign under the player first, then a talker in front),
// then the sword (SwordSwing, its swing frame by frame after: _swingAdvance, the wall check's
// clink; the charge's priming and cost: animation only, no hit), and the charge meter's fill
// (UpdateSwordCharge) on every path but a swing's. On a ladder only the fill. What an action stops
// the game for (a chest's lid and text, a talk, a sign) is an ActionSequence, which RoomSession
// runs as frames of their own (its ACTION step) before the rest of the frame (:32 on).
//
// The game keeps none of this in the save (g_SwordButtonMask, g_TalkingSprite...), so neither does
// this: a new game or a load starts it afresh (OnEnter), but for the latch, which a room's load
// keeps too (OnRoomLoad).
// The dialogue scripts the actions run (RoomSession's, RoomDialogue.cpp: the archive's scripts
// through dialogue::ScriptRunner): each call is one routine's run, as an ActionSequence::Run step,
// or none, why saying what it lacks (a capability, no dialogue data, no textbox): the actions then
// show their placeholder text, logged
class ActionScripts
{
public:
    using Run = std::function<bool(const Joypad& live, ActionSequence::Frame& frame)>;
    // Who speaks, as GetSpeakerCharacter left it (g_SpeakerCharId, g_CurrentTextItem; the voice;
    // g_currentSpeakerScriptID), and for the record what printed (the talker's body, the kind)
    struct Speaker
    {
        uint16_t character = 0;
        uint8_t sfx = 0;
        uint8_t slot = 0;
        int entity = -1;
        TextRequest::Kind kind = TextRequest::Kind::TALK;
    };
    virtual ~ActionScripts() = default;
    // PlayerTalk's RunTextCmd of CharacterScriptTable's entry (a talk's or a sign's)
    virtual Run Character(const Speaker& speaker, std::string& why) = 0;
    // RunShopDialogue's RunTextCmd in original_room's shop: the special item's column (its
    // record's offset: Landstalker::Dialogue::PICK_UP_COLUMN...) for g_ShopItemId, priced first
    // (GetItemShopSellPrice), or with no column the shop record's word for event (0 OnEnter, 1
    // OnLeave, 2 OnPickup, 3 OnPutDown, 4 OnSteal)
    virtual Run Shop(const Speaker& speaker, uint16_t original_room, int event, std::optional<int> column, std::string& why) = 0;
    // GainItem (RunShopItemPickUp outside a shop) for g_ShopItemId
    virtual Run GainItem(std::string& why) = 0;
    // _processPendingDialogue: ProcessDialogueScriptAction of the action a talk's script queued
    // (g_PendingCutsceneAction); abandoned is called if it abandons the talk (its frame goes on
    // at :32). A sign's: refused if it would abandon.
    virtual Run Cutscene(uint16_t id, bool sign, std::function<void()> abandoned, std::string& why) = 0;
    // GetItemFoundString (FR, DE): string index + ItemFoundStringOffsets[the item's article], if
    // the archive has them
    virtual std::optional<uint16_t> FoundString(uint16_t index, uint16_t item) = 0;
};

class PlayerActions : public EntityBehaviours::CarryHost
{
public:
    // What the actions read besides the room: the release's code values, each room's characters
    // (its dialogue slots' speakers, GetRoomCharacters: nullopt for a room with no entry), and the
    // entity types (a speaker's voice, EntityType::talk_sfx)
    struct Data
    {
        std::shared_ptr<const ActionRules> rules;
        std::function<std::optional<std::vector<uint16_t>>(uint16_t room)> characters;
        std::shared_ptr<const EntityTypes> types;
        // The items' entity types start at first_item_type (an item's price is its type's)
        std::shared_ptr<const EntitySpawnRules> spawn_rules;
        // Each room's ShopScript record (FindShopForRoom's, by g_OriginalRoom: AssetSource::
        // GetShopRecord), nullopt for none; no function, none anywhere
        std::function<std::optional<ShopRecord>(uint16_t room)> shop;
    };
    // The room the frame runs in: set by RoomSession before Run
    struct Room
    {
        Player* player = nullptr;
        SpriteList* bodies = nullptr;
        HeightmapCells cells;
        RoomEntities* entities = nullptr;
        const RoomGraphics* graphics = nullptr;
        GameState* state = nullptr;
        // The chest table's room: GetOriginalRoomNum of the current room (OriginalRoom), as
        // LookupChestContents finds it; the current room's index
        uint16_t chest_room = 0;
        uint16_t room = 0;
        // Restart the room's music (RestoreBGM: g_BGM's track again)
        std::function<void()> restore_music;
        // Says what isn't built, each thing once a session
        std::function<void(const std::string&)> log;
        // The entities' scripts, which the carry saves and sets (CheckPickUpEntity's saved
        // behaviour, the put-down's and the throw's words); none, the carry leaves them be
        EntityBehaviours* behaviours = nullptr;
        // The dialogue scripts; none, the talks and shops show placeholder texts
        ActionScripts* scripts = nullptr;
        // LoadSprites outside the frame's own (the talk's turn and turn back, the chest's lid): the
        // sprites listed again and the status icon's step
        std::function<void()> load_sprites;
        // UpdateAnimTiles outside the frame's own (the chest's lid steps, _chestAnimStep and
        // _chOpenAnim): the room's tile animations stepped once
        std::function<void()> update_anim_tiles;
    };

    PlayerActions() = default;
    explicit PlayerActions(Data data);

    // ProcessActionButton on the frame's pad (Player::FramePad, which it may change), after the
    // jump at :30
    void Run(const Room& room);
    // An action stopped the game: its frames, run by RoomSession (empty if none)
    ActionSequence& Sequence() { return sequence; }
    const ActionSequence& Sequence() const { return sequence; }
    // The sounds :31 played this frame (the swing's, the wall check's clink)
    const std::vector<uint8_t>& Sounds() const { return sounds; }
    // The behaviour words :31 wrote this frame (the throw's release, a put-down on a moving
    // platform: EntityBehaviours::SetWord's), each the body's index and the word
    struct WordWrite
    {
        int body = 0;
        uint16_t word = 0;
    };
    const std::vector<WordWrite>& WordWrites() const { return word_writes; }

    // A room has loaded (InitPlayerForRoom, mapload.asm:355-367: nothing carried, the swing's frame
    // kept): the latch stays. keep_running: loaded by a talk's cutscene, in the sequence's running
    // op, which goes on in the new room (the rest of the talk dropped)
    void OnRoomLoad(bool keep_running = false);
    // A game starts, loads, or the player is put in a room from outside the game: all afresh but
    // the latch (as the jump button's, Player::Enter)
    void OnEnter();

    // What the game keeps
    uint8_t SwordButtonMask() const { return sword_button_mask; } // g_SwordButtonMask: CTRLBF bits
    uint8_t SwingFrame() const { return swing_frame; }            // g_SwordSwingFrame
    uint8_t CarryPhase() const { return carry_phase; }             // g_CarryPhase
    std::optional<int> Carried() const { return carried; }        // g_CarriedEntity: a body's index
    uint16_t ThrowBehaviour() const { return throw_behaviour; }   // g_ThrowBehaviour
    std::optional<int> TalkingEntity() const { return talking_entity; } // g_TalkingSprite: a body's index
    std::optional<uint16_t> Speaker() const { return speaker; }   // g_SpeakerCharId
    uint8_t TalkSfx() const { return talk_sfx; }                  // g_TalkSoundEffect
    uint8_t SpeakerSlot() const { return speaker_slot; }          // g_currentSpeakerScriptID
    uint16_t PendingCutsceneAction() const { return ram.pending_cutscene; }
    // The script RAM the dialogue shares (g_YesNoPromptResult, g_PendingCutsceneAction,
    // g_ShopItemId, the no-money latch, g_GameFlagProgress)
    dialogue::ScriptRam& Ram() { return ram; }
    const dialogue::ScriptRam& Ram() const { return ram; }
    void SetSwordButtonMask(uint8_t mask) { sword_button_mask = mask; }

    // The probe in front of the player (_interactScanInit and the scan loops, playeractions.asm:
    // 468-496): the bodies (the player's first) whose side facing the player is reach steps or
    // fewer away, which overlap the player's lateral range inset by rules.inset on both sides, and
    // whose z range overlaps the player's (strictly), and that take passes. Of them: LOWEST_Z the
    // lowest z, ties to the later (the pick-up's and chest's: cmp.w Z(a0),d6 / bcs), none if that
    // z's low byte is $FF (cmpi.b #$FF,d6: the "none" test); LAST the last (the talk's). Every body
    // is looked at, however many (no 15-slot table). The index, or -1.
    enum class Choose
    {
        LOWEST_Z,
        LAST,
    };
    // shift moves the first position on (the talk's across a counter: 16 steps a cell).
    static int Probe(const SpriteList& bodies, const ActionRules::Probe& rules, int reach, Choose choose,
                     const std::function<bool(const SpriteBody&)>& passes, uint16_t shift = 0);

    // The interact and state bits the probes read (entity.inc)
    static constexpr uint8_t IF_TALKABLE = 0x10;
    // The pad's bits (controls.inc CTRLBF_*): A and C
    static constexpr uint8_t BUTTONS_AC = 0x60;

    // The joypad as the game's bits (g_Controller1State)
    static uint8_t Bits(const Joypad& pad);

    // The action word's attack bits (actions.inc: ACT_ATTACK1-4 $0100-$0400, the mask $0700)
    static constexpr uint16_t ATTACK_MASK = 0x0700;
    static constexpr uint16_t ATTACK1 = 0x0100, ATTACK2 = 0x0200, ATTACK3 = 0x0300, ATTACK4 = 0x0400;

    // The wall sign the player reads (CheckTalk, playeractions.asm:633-649, 748-795): the dialogue
    // slot of floor type floor (their cell's, & $3F) faced from facing (RotationAndSize & $C0), or
    // none (the scan for a talker then)
    static std::optional<uint8_t> SignSlot(const ActionRules::Signs& signs, uint8_t floor, uint8_t facing);
    // The charge meter's fill a frame (IncrementSwordCharge, playerstats.asm:133-161): the Golden
    // Statue's timer counted down and its rate while it runs, else the ring's or the base's; none
    // once the meter is at full (GameStateRules::sword_charge_full), and never past it
    static void IncrementSwordCharge(GameState& state, const ActionRules::SwordCharge& rules);
    // DecreaseSwordCharge (playerstats.asm:164-171): less amount, 0 if that leaves it negative (bpl)
    static void DecreaseSwordCharge(GameState& state, uint16_t amount);
    // The sword a swing primes (SwordSwing's g_ChargedSword): none (0) below prime_at, else the
    // equipped sword (g_EquippedSword's byte) if it's one of primes, else prime_default
    static uint8_t PrimedSword(const ActionRules::Sword& rules, uint16_t meter, uint8_t equipped);
    // _swordWallCheck (playeractions.asm:420-462): the player's box (bodies[0], put back after) grown
    // by reach forward and to one side, as the code grows it by facing; true if the highest
    // heightmap floor under it is above their z
    static bool SwordWallClinks(SpriteList& bodies, const HeightmapCells& cells, uint16_t reach);
    // A frame of the swing in progress (_swingAdvance, playeractions.asm:379-414): from frame (the
    // last frame's g_SwordSwingFrame) and action (Player_Action), the new ones; clinks the wall
    // check, asked from attack2 on; eat whether _swingTail masks the pad (on the ground: the
    // playback's test is the caller's)
    struct SwingStep
    {
        uint8_t frame = 0;
        uint16_t action = 0;
        bool clink = false;
        bool eat = false;
    };
    static SwingStep AdvanceSwing(const ActionRules::Sword& rules, uint8_t frame, uint16_t action, const std::function<bool()>& clinks);
    // _putDown on a platform that moves: the object's BehavParam:BehavCmd word, PutDownObject (or
    // PutDownItem for an object on Item, command), its param the delay if the platform faces the
    // other way from the player (comes at them: facing ^ $80), else 0
    static uint16_t PlatformPutDownWord(const ActionRules& rules, uint8_t command, uint8_t facing, uint8_t platform_facing);
    // CheckPickUpEntity's two scans (playeractions.asm:510-584) before the room above the head is
    // checked: _puUnderLoop, the first body standing on the player (SpriteUnderneath 0) that isn't
    // hidden and can be lifted, and _puScan/_puLoop, the probe in front for one that can be lifted
    // and, if it talks, faces the player (Choose::LOWEST_Z). Liftable: IF_LIFTABLE, and not being
    // thrown or put down (BHV_THROWN_OBJECT, BHV_PUT_DOWN_OBJECT: the carry commands thrown and
    // put_down). The index, or -1.
    static int PickUpUnder(const SpriteList& bodies, const ActionRules& rules);
    static int PickUpFront(const SpriteList& bodies, const ActionRules& rules);
    // CheckOpenChest's scan (playeractions.asm:838-871, to _chResolve): the probe in front for a
    // sprite of the chest's graphic that isn't hidden (Choose::LOWEST_Z). The index, or -1.
    static int ChestInFront(const SpriteList& bodies, const ActionRules& rules);

    // EB_Item's calls (EntityBehaviours::CarryHost), in the room of the last Run, g_ShopItemId the
    // item's. Without a ShopScript record for the original room (Data::shop) the pick-up is
    // GainItem: a sequence that stops the game. With one, RunShopDialogue(+8, +4); the put-down's
    // is RunShopDialogue(+$A, +6) (its gates fail outside a shop). The shopkeeper's scripts and
    // code aren't run yet: a placeholder text says what would (the item stays carried, no gold
    // taken), but for the special items' GainItem (the game's).
    // The shop events (shopactions.asm): RunShopWelcome, RunShopFarewell, RunShopItemPickUp,
    // RunShopPutDown and RunShopSteal, each RunShopDialogue with its record word and (the item
    // events) its special items' column
    enum class ShopEvent
    {
        ENTER,
        LEAVE,
        PICKUP,
        PUT_DOWN,
        STEAL,
    };
    static const char* ShopEventName(ShopEvent event); // OnEnter, OnLeave, OnPickup, OnPutDown, OnSteal
    // A door's (CheckShopEnter after the warp, CheckShopExit before it) or the Wholesaler's stairs'
    // (RunShopFarewell) event in room: RunShopDialogue, as the pick-up's. True if it started a
    // sequence (Sequence(), which RoomSession runs as frames of the room change).
    bool RunShopEvent(const Room& room, ShopEvent event);
    // g_ShopItemId: the item EB_Item last lifted or put down (the steal's item, however stale)
    uint8_t ShopItem() const { return ram.shop_item; }
    // GetItemShopSellPrice: the item's price (its type's, the id & rules.item_mask) * the record's
    // modifier (Life Stock's for rules.lifestock) >> rules.price_shift, as muls.w and asr.l make
    // it; nullopt if the item has no price (no item type)
    static std::optional<int32_t> SellPrice(const ShopRecord& shop, const ActionRules::Shop& rules, uint8_t item,
                                            std::optional<uint16_t> price);
    // RunShopSpecialItemScript's record: the first of the shop's whose item is item (its room
    // any or the original room's: the shop's list holds those only); null if none
    static const ShopSpecialItem* FindSpecialItem(const ShopRecord& shop, uint8_t item);
    void ShopItemPickUp(std::size_t index, uint8_t item, std::function<void(bool used_up)> after) override;
    void ShopItemPutDown(std::size_t index, uint8_t item, std::function<void(bool used_up)> after) override;
    void EndCarry(uint16_t lower) override;
    void SetButtonLatch(uint8_t latch) override { sword_button_mask = latch; }
    bool StartedSequence() const override { return started_sequence; }
    // (CB7) EB_Loot's item: GetItem now, then the loot's found string (ActionRules::Loot) in a
    // sequence that stops the game
    void LootItem(std::size_t index, uint8_t item, std::function<void()> after) override;

private:
    // The steps of ProcessActionButton's dispatch; each true if it took the press (carry set)
    bool CheckPickUp(const Room& room);
    bool CheckOpenChest(const Room& room);
    bool CheckTalk(const Room& room);
    void SwordSwing(const Room& room);
    // _swingAdvance, a frame of the swing in progress, and its wall check
    void SwingAdvance(const Room& room);
    void UpdateSwordCharge(const Room& room);
    // _carryUpdate (playeractions.asm:65-142), a frame of the carry; its put-down (_putDown,
    // _placeCarriedFwd, _moveEntityFwd), its throw's phases (_throwPhase, _throwTail) and its end
    // (_carryEnd)
    void CarryUpdate(const Room& room);
    void PutDown(const Room& room, SpriteBody& object);
    void ThrowPhase(const Room& room, SpriteBody& object, uint8_t phase);
    void CarryEnd(const Room& room);
    // RunShopDialogue (shopactions.asm:77-98): its gates (a talkable sprite with dialogue slot 0,
    // GetSpriteDialogue; slot 0's character, GetSpeakerCharacter by g_OriginalRoom; the record,
    // FindShopOrError), then the special item's word or the record's, run by RunShopAction. index
    // and after are the item's (EB_Item's), for a GainItem; true if a sequence started.
    bool RunShopDialogue(const Room& room, ShopEvent event, std::optional<std::size_t> index = std::nullopt,
                         std::function<void(bool used_up)>* after = nullptr);
    // The shop's action runner (the seam the shop scripts will run in): GainItem the game's;
    // CS_NULL nothing; anything else a placeholder text saying what would run
    bool RunShopAction(const Room& room, ShopEvent event, const ShopRecord& shop, const ShopAction& action, bool special,
                       uint16_t character, std::optional<std::size_t> index, std::function<void(bool used_up)>* after);
    // GetSpeakerSfx: the voice of the first talkable sprite with dialogue slot slot
    uint8_t SpeakerSfx(const Room& room, uint8_t slot) const;
    // The item's price (its type's ItemProperties) for item & rules.item_mask, if it has one
    std::optional<uint16_t> ItemPrice(uint8_t item) const;
    // GainItem (shopactions.asm:105-176): the item lifted outside a shop, item its id
    void GainItem(const Room& room, std::size_t index, uint8_t item, std::function<void(bool used_up)> after);
    // The talk to an entity found (_talkStart) and PlayerTalk (scriptfuncs_speaker.asm:20-41); a
    // wall sign's (_signTalk: the slot, PlayerTalk, no turn, g_TalkingSprite left as it was)
    void TalkStart(const Room& room, int body_index);
    void SignTalk(const Room& room, uint8_t slot, uint8_t floor);
    // body_index: the talker's body, or 0 for a wall sign (its floor type: sign_floor)
    void PlayerTalk(const Room& room, int body_index, std::optional<uint8_t> sign_floor = std::nullopt);
    // The character's script (Room::scripts), then _processPendingDialogue; with no script runner
    // (or one that can't run it) a placeholder text in its place
    void RunCharacterScript(const Room& room, uint16_t character, int body_index, std::optional<uint8_t> sign_floor);
    // _processPendingDialogue's step after the script (a Run that starts once the script is over)
    void QueuePendingCutscene(const Room& room, bool sign);
    // The masks on the frame's pad: clr.b (the pick-up's and chest's), andi.b #CTRLBF_AC (talk's
    // and put-down's), and _eatAC's and SwordSwing's andi.b, skipped while buttons are played
    void ClearPad(const Room& room);
    void MaskAC(const Room& room);
    void EatAC(const Room& room);
    void SetWord(const Room& room, int body, uint16_t word);
    // GetItemFoundString's string for a request with an article index (FR, DE), through the
    // scripts' table (none: left for the text host)
    static void ResolveFoundString(const Room& room, TextRequest& request);
    void Log(const Room& room, const std::string& key, const std::string& message);

    Data data;
    ActionSequence sequence;
    std::vector<uint8_t> sounds;
    std::vector<WordWrite> word_writes;
    uint8_t sword_button_mask = 0;
    uint8_t swing_frame = 0;
    uint8_t carry_phase = 0;
    std::optional<int> carried;
    uint16_t throw_behaviour = 0;
    // The room of the last Run, which EB_Item's calls at :37 run in
    Room frame_room;
    bool started_sequence = false;
    std::optional<int> talking_entity;
    std::optional<uint16_t> speaker;
    uint8_t speaker_slot = 0;
    uint8_t talk_sfx = 0;
    // g_PendingCutsceneAction and g_ShopItemId are ram's
    dialogue::ScriptRam ram;
    // Before the talk's _talkFinish (an abandon skips it, and UpdateSwordCharge): the frame's pad,
    // the latch and the meter
    Joypad talk_pad_before;
    uint8_t talk_mask_before = 0;
    uint16_t talk_charge_before = 0;
    std::set<std::string> logged;
};

#endif // _PLAYER_ACTIONS_H_
