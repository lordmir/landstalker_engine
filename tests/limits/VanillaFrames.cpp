// vanilla_frames_test: whole frames as the engine draws them (src/FrameParts.h, the frame
// composition main.cpp draws with: the room view, the sprites besides the session's (Friday, the
// quake's debris, the hit overlays), the HUD, the dialogue box, the FPS box and the menu, in main's
// order), headless (SDL's dummy video driver and its software renderer), from each release's
// archive, against a golden file of each frame's FNV-1a-64: so that no vanilla pixel moves while the
// engine's hardware limits are removed (the limits design's V0: its golden is regenerated at each
// stage's base and must not change through the stage).
//
// The frames, at 320x224:
// - rooms: every room (or every stride'th), entered at its player start with its default-flag
//   entities, the textbox up with one line of text, the HUD over it;
// - colours, in a few rooms (the lava's 524, the first shop, the first church, the first with an
//   entity in palette line 3): darkness 1-7 and -1 to -7, of 58 colours and of all 64 (the HUD's and
//   the textbox's too), and every visual effect (the warp pads' sweep, the tree warp's waves, the
//   black, white and red flashes, the Nole warp out and in, its dim, whitening, stars and Kazalt
//   pairs), sampled through;
// - the session's frames: the lava room's palette animation, the player's colours in every sword
//   and armour, the HUD at no, one and full health under each fade of all 64 colours, Friday
//   hovering over the player (a new game's), the Gaia quake's debris (S-CB11-3), a Reaper's fireball
//   burn (S-CB10-1);
// - the menu: fading in, the Use/Equip prompt, the Use screen (an item used up: its depleted icon)
//   and the Equip screen (the gear not worn dimmed).
// Twice: with 32-bit textures (all of them), and with 8-bit ones (RoomView::UseIndexedTextures,
// forced), but for the frames with a mirrored sprite (SDL's software renderer draws a mirrored 8-bit
// texture without its palette). And a wide set (480x224: the rooms with the textbox up, a sprite
// beside it) in its own golden file; and in those rooms, with no golden, that the room and its sprites show
// beside the textbox as they do without it, and nothing shows through it (TextboxOverRoom).
// Besides the hashes, that the frames show what they're for (Friday, the debris, an overlay, the
// textbox, the menu's screens), and that a session's own fade of all 64 colours (StartGame's) reaches
// the HUD and the textbox as the colours' frames give it them; that a view a scene holds stays
// (HeldView); and that the Spell Book's ripple reaches the picture (SpellBookRipple).
//
// In a golden file of their own (_effects), the frames of what the game does to the colours in a
// session (EffectFrames), each through the session's events as main.cpp shows it: the poison's flash,
// the shop's no money, the church's cure, the Spell Book's pulse and ripple, a lit room of the
// Labyrinth, Friday's spell and a cutscene's sword tiles and colours.
//
// Then the frames of the archive redrawn in own colours that its palette files give (OwnColourArchive.h)
// against the same golden files, an eighth of the rooms: what the files give reaches the picture through
// the running session, and goes with everything the game does to the colours. Not the frames in which the
// game writes other colours to named slots, which own colours don't follow: the Nole warp's flashing pair
// and the sword tiles'.
//
//   vanilla_frames_test --golden DIR [--write] [--out DIR] [--stride N] RELEASE=ARCHIVE...
//
// DIR holds vanilla_frames_<release>.txt and vanilla_frames_<release>_wide.txt and _effects.txt (release in
// lower case); --write writes them instead of comparing; --out: each frame that differs is saved there as
// a PNG. The archives are the user's (not run by ctest). Run from build/ (the engine's fonts,
// ENGINE_ASSETS_DIR, are the source tree's).
#include "Check.h"

#include "ArchiveOverlay.h"
#include "limits/OwnColourArchive.h"

#include "AssetSource.h"
#include "DefaultAssets.h"
#include "DialogueBox.h"
#include "EntityPlacement.h"
#include "FpsBox.h"
#include "FrameParts.h"
#include "GameStart.h"
#include "Graphics.h"
#include "Hud.h"
#include "InventoryMenu.h"
#include "NewGame.h"
#include "RoomSession.h"
#include "RoomTransitions.h"
#include "RoomView.h"
#include "SessionSprites.h"
#include "StateMenu.h"
#include "combat/Faint.h"
#include "combat/PlayerDamage.h"
#include "combat/EnemyDamage.h"
#include "combat/Quake.h"
#include "combat/Spawn.h"
#include "combat/Status.h"
#include "ControllerEntropy.h"
#include "DriverClock.h"
#include "state/GameRules.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace
{
    using Tiles = GameState::Transient::Combat::EffectTiles;

    std::string golden_dir;
    std::string out_dir;
    bool write_golden = false;
    bool own_colours = false; // The frames drawn now are of the archive redrawn in own colours
    int stride = 1;

    // FNV-1a, 64 bits
    uint64_t Fnv1a64(const uint8_t* data, std::size_t size, uint64_t hash = 0xCBF29CE484222325ull)
    {
        for (std::size_t i = 0; i < size; ++i)
        {
            hash ^= data[i];
            hash *= 0x100000001B3ull;
        }
        return hash;
    }

    std::string Hex(uint64_t value)
    {
        char text[17];
        std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(value));
        return text;
    }

    std::string Lower(std::string text)
    {
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return text;
    }

    // What the frames showed, besides their hashes
    struct Seen
    {
        int friday = 0, debris = 0, overlay = 0, textbox = 0, menu_use = 0, menu_equip = 0, skipped_mirrored = 0;
    };

    // A release's frames: each frame's name and hash, in order
    struct Frames
    {
        std::vector<std::pair<std::string, std::string>> hashes;
        Seen seen;
    };

    // The parts a pass draws with: a window of SDL's dummy video driver drawn by its software renderer
    // (destroyed last: it quits SDL), the UI and the room view as main.cpp's Init makes them, and the
    // player's graphics
    struct Pass
    {
        std::shared_ptr<Graphics> graphics;
        std::optional<frame_parts::Ui> ui;
        std::shared_ptr<RoomView> view;
        std::shared_ptr<InventoryMenu> menu;
        std::shared_ptr<GameState> hud_state; // The state the HUD shows
        frame_parts::PlayerGraphics player;
        bool indexed = false;
        std::string prefix;

        ~Pass()
        {
            menu.reset();
            view.reset();
            ui.reset();
        }
    };

    std::shared_ptr<Graphics> MakeHeadlessGraphics(int width, int height)
    {
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
        SDL_SetHint(SDL_HINT_RENDER_DRIVER, SDL_SOFTWARE_RENDERER);
        SDL_SetLogPriority(SDL_LOG_CATEGORY_INPUT, SDL_LOG_PRIORITY_CRITICAL);
        if (!SDL_Init(SDL_INIT_VIDEO))
        {
            throw std::runtime_error(std::string("SDL_Init: ") + SDL_GetError());
        }
        return std::make_shared<Graphics>(static_cast<unsigned>(width), static_cast<unsigned>(height), "vanilla frames");
    }

    // The entities' data as main.cpp's LoadEntityData gives it (its sheets by sprite id, the player's
    // given; the archive's Lua without the player's ceiling)
    RoomEntities::Data EntityData(const std::shared_ptr<const AssetSource>& assets, std::shared_ptr<const SpriteSheet> player_sheet)
    {
        RoomEntities::Data data;
        data.behaviours = assets->GetBehaviours();
        data.types = std::shared_ptr<const EntityTypes>(assets, &assets->GetEntityTypes());
        data.rules = std::shared_ptr<const EntitySpawnRules>(assets, &assets->GetEntitySpawnRules());
        data.status_bar = assets->GetStatusBarPalette();
        auto sheets = std::make_shared<std::map<uint8_t, std::shared_ptr<const SpriteSheet>>>();
        (*sheets)[frame_parts::PLAYER_GRAPHIC] = std::move(player_sheet);
        data.sheets = [assets, sheets](uint8_t id) -> std::shared_ptr<const SpriteSheet> {
            const auto found = sheets->find(id);
            if (found != sheets->end())
            {
                return found->second;
            }
            std::shared_ptr<const SpriteSheet> sheet;
            try
            {
                sheet = std::make_shared<const SpriteSheet>(assets->GetSprite(id));
            }
            catch (const std::exception&)
            {
            }
            (*sheets)[id] = sheet;
            return sheet;
        };
        data.room_actions = GameRoomActions(assets);
        data.actions = std::shared_ptr<const ActionRules>(assets, &assets->GetActionRules());
        data.room_characters = [assets](uint16_t room) -> std::optional<std::vector<uint16_t>> {
            try
            {
                return assets->GetRoomCharacters(room);
            }
            catch (const std::exception&)
            {
                return std::nullopt;
            }
        };
        data.room_shop = [assets](uint16_t room) -> std::optional<ShopRecord> {
            try
            {
                return assets->GetShopRecord(room);
            }
            catch (const std::exception&)
            {
                return std::nullopt;
            }
        };
        data.scripts = assets->GetScripts();
        return data;
    }

    // A player's session as main.cpp's Init makes it (the rules it sets), on state
    std::unique_ptr<RoomSession> MakeSession(const std::shared_ptr<const AssetSource>& assets, const Pass& pass,
                                             std::shared_ptr<GameState> state, MusicClock* clock)
    {
        auto session = std::make_unique<RoomSession>([assets](uint16_t index) { return assets->GetRoom(index); }, assets->GetPhysicsRules(),
                                                     assets->GetInputPlaybackRules(), assets->GetRoomMusic(),
                                                     EntityData(assets, pass.player.sheet), state, assets->GetRoomTransitions());
        session->SetPlaybackGuard(true);
        session->SetFridayRules(&assets->GetFridayRules());
        if (assets->GetCutscenesError().empty())
        {
            session->SetCutscenes(std::shared_ptr<const Landstalker::Cutscenes::CutsceneSet>(assets, &assets->GetCutscenes()));
        }
        session->SetMusicClock(clock);
        session->SetPlayerDamage(std::make_shared<const combat::PlayerDamageRules>(
                                     combat::MakePlayerDamageRules(assets->GetCombatRules(), assets->GetInputPlaybackRules())),
                                 std::shared_ptr<const EquipmentRules>(assets, &assets->GetEquipmentRules()));
        session->SetEnemyDamage(std::make_shared<const combat::EnemyDamageRules>(
            combat::MakeEnemyDamageRules(assets->GetCombatRules(), assets->GetActionRules())));
        session->SetSpawnRules(std::make_shared<const combat::SpawnRules>(
            combat::MakeSpawnRules(assets->GetCombatRules(), assets->GetProjectilePalettes(), assets->GetProjectilePalette2())));
        session->SetQuakeRules(std::make_shared<const combat::QuakeRules>(combat::MakeQuakeRules(assets->GetCombatRules())));
        session->SetFaintRules(std::make_shared<const combat::FaintRules>(
            combat::MakeFaintRules(assets->GetCombatRules(), assets->GetInputPlaybackRules())));
        session->SetControllerEntropy(MakeControllerEntropy(assets->GetCombatRules()));
        session->SetStatusRules(std::make_shared<const combat::StatusRules>(combat::MakeStatusRules(assets->GetCombatRules())));
        // The engine's "no player damage" off, as in every test
        session->SetPlayerDamageOff(false);
        session->SetViewSize(static_cast<int>(pass.view->GetViewWidth()), static_cast<int>(pass.view->GetViewHeight()));
        return session;
    }

    class Run
    {
    public:
        Run(std::shared_ptr<const AssetSource> assets, std::shared_ptr<const ClockBank> clock_bank, const DefaultAssets& defaults,
            Frames& frames)
            : assets(std::move(assets)), clock_bank(std::move(clock_bank)), defaults(defaults), frames(frames)
        {
        }

        // A session afresh, with the sound driver's clock afresh (the last session's is done with)
        std::unique_ptr<RoomSession> NewSession(const Pass& pass, std::shared_ptr<GameState> state)
        {
            clock = MakeDriverClock(*clock_bank);
            return MakeSession(assets, pass, std::move(state), clock.get());
        }

        // The parts of a pass, in a view of width x height game pixels
        std::unique_ptr<Pass> MakePass(int width, int height, bool indexed, const std::string& prefix)
        {
            auto pass = std::make_unique<Pass>();
            pass->graphics = MakeHeadlessGraphics(width, height);
            pass->indexed = indexed;
            pass->prefix = prefix;
            pass->hud_state = MakeNewGame(*assets);
            pass->ui = frame_parts::MakeUi(pass->graphics, assets, defaults, pass->hud_state);
            pass->ui->dialogue->SetAdvanceKeys({});
            pass->view = frame_parts::MakeRoomView(pass->graphics, *assets);
            pass->view->UseIndexedTextures(indexed);
            const auto player = frame_parts::LoadPlayer(*assets, pass->hud_state.get());
            if (!player)
            {
                throw std::runtime_error("no player graphics");
            }
            pass->player = *player;
            pass->view->SetPlayerPalette(pass->player.palette);
            pass->view->SetSpriteSheet(session_sprites::STATUS_ICON_SPRITE,
                                       session_sprites::MakeStatusIconSheet(*assets, combat::MakeStatusRules(assets->GetCombatRules())));
            pass->menu = frame_parts::MakeInventoryMenu(pass->graphics, assets, *pass->ui);
            pass->menu->SetTop(std::max(pass->ui->hud->GetExternalHeightPixels(),
                                        pass->ui->fps->GetY() + pass->ui->fps->GetExternalHeightPixels()));
            return pass;
        }

        // Draw what main.cpp's SDL_AppIterate draws (the sprites, then the drawables in order;
        // the menu's while it shows) and keep its hash
        void Shot(Pass& pass, const std::string& name, const RoomSession* session, const GameState* state, bool menu = false)
        {
            if (session && !menu)
            {
                sprites.Show(*pass.view, *session, state, assets.get());
            }
            const auto& shown = sprites.GetShown();
            if (pass.indexed && !menu && std::any_of(shown.begin(), shown.end(), [](const RoomView::SpriteDraw& d) { return d.hflip; }))
            {
                ++frames.seen.skipped_mirrored;
                return;
            }
            if (!pass.indexed && !menu)
            {
                for (const RoomView::SpriteDraw& draw : shown)
                {
                    frames.seen.friday += draw.sheet == session_sprites::FRIDAY_SPRITE;
                    frames.seen.debris += draw.sheet == frame_parts::DEBRIS_SPRITE;
                    frames.seen.overlay += draw.sheet >= frame_parts::OVERLAY_SPRITE_FIRST && draw.sheet < frame_parts::DEBRIS_SPRITE;
                }
                frames.seen.textbox += pass.ui->dialogue->GetPrinter().BoxVisible();
            }
            const auto drawables = menu ? frame_parts::MenuDrawables(pass.menu, pass.ui->hud, pass.ui->fps)
                                        : frame_parts::Drawables(pass.view, pass.ui->dialogue, pass.ui->hud, pass.ui->fps);
            SDL_Renderer* renderer = pass.graphics->GetRenderer();
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
            SDL_RenderClear(renderer);
            for (const auto& drawable : drawables)
            {
                drawable->Draw(renderer);
            }
            SDL_Surface* read = SDL_RenderReadPixels(renderer, nullptr);
            SDL_Surface* rgba = read ? SDL_ConvertSurface(read, SDL_PIXELFORMAT_RGBA32) : nullptr;
            SDL_DestroySurface(read);
            CHECK_MSG(rgba != nullptr, name + ": read back (" + SDL_GetError() + ")");
            if (!rgba)
            {
                return;
            }
            uint64_t hash = Fnv1a64(reinterpret_cast<const uint8_t*>(&rgba->w), sizeof rgba->w);
            hash = Fnv1a64(reinterpret_cast<const uint8_t*>(&rgba->h), sizeof rgba->h, hash);
            for (int y = 0; y < rgba->h; ++y)
            {
                hash = Fnv1a64(static_cast<const uint8_t*>(rgba->pixels) + static_cast<std::ptrdiff_t>(y) * rgba->pitch,
                               static_cast<std::size_t>(rgba->w) * 4, hash);
            }
            const std::string key = pass.prefix + " " + name;
            frames.hashes.emplace_back(key, Hex(hash));
            if (!out_dir.empty())
            {
                shots[key] = rgba;
            }
            else
            {
                SDL_DestroySurface(rgba);
            }
        }

        // The frames that differ from the golden ones, saved (then every shot is freed)
        void SaveShots(const std::set<std::string>& differing, const std::string& release)
        {
            for (auto& [key, surface] : shots)
            {
                if (differing.count(key))
                {
                    std::string file = release + "_" + key;
                    std::replace(file.begin(), file.end(), ' ', '_');
                    SDL_SavePNG(surface, (std::filesystem::path(out_dir) / (file + ".png")).string().c_str());
                }
                SDL_DestroySurface(surface);
            }
            shots.clear();
        }

        // The colours a fade or an effect leaves (main.cpp's ApplySessionEvents' lambda: the HUD's
        // and the textbox's at the status bar's level, all 64 colours' fades only)
        static void Colour(Pass& pass, const VisualEffect& effect, int darkness, bool whole)
        {
            pass.view->SetColourState(effect, darkness, whole);
            const int level = whole ? darkness : 0;
            pass.ui->hud->ShowEffect(effect, level);
            pass.ui->dialogue->ShowEffect(effect, level);
        }

        // Enter a room as main.cpp's ShowRoom does (the player at start, or at its player start)
        void EnterRoom(Pass& pass, RoomSession& session, GameState& state, uint16_t room, std::optional<EntityPosition> start,
                       RoomSession::EnterMode mode, const std::vector<RoomEntity>& more = {})
        {
            pass.view->SetColourState({}, 0);
            RoomGraphics graphics = assets->GetRoom(room);
            graphics.entities.insert(graphics.entities.end(), more.begin(), more.end());
            state.original_room = OriginalRoom(assets->GetRoomTransitions(), room);
            if (mode == RoomSession::EnterMode::DEBUG)
            {
                GameRules::ClearRoomScratch(state);
            }
            const EntityPosition where = start ? *start : FindPlayerStart(graphics);
            session.Enter(std::move(graphics), where, mode);
            pass.view->SetColourState(session.GetTransition(), session.GetDarkness(), session.IsWholePaletteFade());
            pass.view->SetRoom(*session.GetRoom());
            session_sprites::SetRoomSprites(*pass.view, session);
        }

        // A frame of the session, as main.cpp's SDL_AppIterate runs it (OnTick, then
        // ApplySessionEvents' view feeds)
        void Tick(Pass& pass, RoomSession& session, GameState& state, const Joypad& pad)
        {
            session.OnTick(pad);
            frame_parts::ApplyColourState(*pass.view, session, pass.ui->hud.get(), pass.ui->dialogue.get());
            session_sprites::ApplyViewEvents(*pass.view, session, [&pass, &session](const RoomGraphics& room) { pass.view->SetRoom(room); },
                                             [](const std::exception&) {});
            if (session.GetEvents().player_palette_changed)
            {
                frame_parts::ApplyPlayerColours(*pass.view, session, pass.player, &state, assets.get());
            }
        }

        // The textbox up with one line of text, printed and waiting on its prompt
        void PrintLine(Pass& pass)
        {
            DialogueBox& box = *pass.ui->dialogue;
            box.DisplayText(TextFromCodes("Vanilla frames{WAIT_FOR_INPUT}"));
            for (int n = 0; n < 300 && !box.GetPrinter().ContinueArrowVisible(); ++n)
            {
                box.OnTick(0);
            }
        }

        void CloseBox(Pass& pass)
        {
            DialogueBox& box = *pass.ui->dialogue;
            // (Its prompt answered, A pressed and let go)
            box.CloseTextbox();
            for (int n = 0; n < 300 && (!box.IsIdle() || box.GetPrinter().BoxVisible()); ++n)
            {
                dialogue::TextPad pad;
                pad.a = n % 8 == 4;
                box.GetPrinter().Step(pad);
            }
            CHECK_MSG(!box.GetPrinter().BoxVisible(), "the textbox closed");
        }

        // Every room (each stride'th), the textbox up
        void Rooms(Pass& pass, int every)
        {
            auto state = MakeNewGame(*assets);
            auto session = NewSession(pass, state);
            PrintLine(pass);
            for (std::size_t r = 0; r < assets->GetRoomCount(); r += static_cast<std::size_t>(every))
            {
                const auto room = static_cast<uint16_t>(r);
                try
                {
                    EnterRoom(pass, *session, *state, room, std::nullopt, RoomSession::EnterMode::DEBUG);
                }
                catch (const std::exception& e)
                {
                    session->Leave();
                    frames.hashes.emplace_back(pass.prefix + " room" + std::to_string(room), std::string("unshown"));
                    continue;
                }
                Shot(pass, "room" + std::to_string(room), session.get(), state.get());
            }
            CloseBox(pass);
        }

        // What a frame of the room shows now, the dialogue box drawn or not
        static std::vector<uint32_t> DrawRoom(Pass& pass, bool with_box)
        {
            SDL_Renderer* renderer = pass.graphics->GetRenderer();
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
            SDL_RenderClear(renderer);
            for (const auto& drawable : frame_parts::Drawables(pass.view, pass.ui->dialogue, pass.ui->hud, pass.ui->fps))
            {
                if (with_box || drawable != pass.ui->dialogue)
                {
                    drawable->Draw(renderer);
                }
            }
            SDL_Surface* read = SDL_RenderReadPixels(renderer, nullptr);
            SDL_Surface* rgba = read ? SDL_ConvertSurface(read, SDL_PIXELFORMAT_RGBA32) : nullptr;
            SDL_DestroySurface(read);
            std::vector<uint32_t> pixels;
            for (int y = 0; rgba && y < rgba->h; ++y)
            {
                const auto* row = reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(rgba->pixels) + static_cast<std::ptrdiff_t>(y) * rgba->pitch);
                pixels.insert(pixels.end(), row, row + rgba->w);
            }
            SDL_DestroySurface(rgba);
            return pixels;
        }

        // The textbox over the room, in a view wider than the box: whatever is beside the box shows as
        // without it, the sprites on its lines too (the game's masking sprites, which would hide them
        // right across the view, aren't modelled); and behind it nothing shows, whatever the room draws
        void TextboxOverRoom(Pass& pass, int every, const std::string& release)
        {
            auto state = MakeNewGame(*assets);
            auto session = NewSession(pass, state);
            PrintLine(pass);
            const DialogueBox& box = *pass.ui->dialogue;
            // In the frame's pixels, one to a game pixel in this pass: the box is at the view's bottom, in
            // its middle (LayOutUi)
            const auto pixels = [](float units) { return static_cast<int>(units / Graphics::UNITS_PER_GAME_PIXEL); };
            const int width = pixels(static_cast<float>(pass.graphics->GetWholeWidth()));
            const int height = pixels(static_cast<float>(pass.graphics->GetWholeHeight()));
            const int left = (width - pixels(box.GetWidthPixels())) / 2;
            const int right = left + pixels(box.GetWidthPixels());
            const int top = height - pixels(box.GetHeightPixels());
            int beside = 0, behind = 0, drawn = 0;
            std::vector<uint32_t> first_box;
            for (std::size_t r = 0; r < assets->GetRoomCount(); r += static_cast<std::size_t>(every))
            {
                const auto room = static_cast<uint16_t>(r);
                try
                {
                    EnterRoom(pass, *session, *state, room, std::nullopt, RoomSession::EnterMode::DEBUG);
                }
                catch (const std::exception&)
                {
                    session->Leave();
                    continue;
                }
                sprites.Show(*pass.view, *session, state.get(), assets.get());
                const auto with_box = DrawRoom(pass, true);
                const auto without = DrawRoom(pass, false);
                pass.view->HideSprites();
                const auto no_sprites = DrawRoom(pass, false);
                if (with_box.size() != static_cast<std::size_t>(width) * height || without.size() != with_box.size() ||
                    no_sprites.size() != with_box.size())
                {
                    CHECK_MSG(false, release + ": a frame of the wide view read back, " + std::to_string(width) + "x" + std::to_string(height) +
                                         ", not " + std::to_string(with_box.size()) + " pixels");
                    return;
                }
                ++drawn;
                int changed = 0;
                std::vector<uint32_t> in_box;
                bool sprite_beside = false, sprite_behind = false;
                for (int y = 0; y < height; ++y)
                {
                    for (int x = 0; x < width; ++x)
                    {
                        const std::size_t i = static_cast<std::size_t>(y) * width + x;
                        const bool inside = x >= left && x < right && y >= top;
                        if (inside)
                        {
                            in_box.push_back(with_box[i]);
                            sprite_behind = sprite_behind || without[i] != no_sprites[i];
                            continue;
                        }
                        changed += with_box[i] != without[i];
                        sprite_beside = sprite_beside || (y > top && without[i] != no_sprites[i]);
                    }
                }
                CHECK_MSG(changed == 0, release + " room " + std::to_string(room) + ": beside the textbox the room and its sprites as without it (" +
                                            std::to_string(changed) + " pixels not)");
                if (first_box.empty())
                {
                    first_box = in_box;
                }
                CHECK_MSG(in_box == first_box, release + " room " + std::to_string(room) + ": nothing shows through the textbox");
                beside += sprite_beside;
                behind += sprite_behind;
            }
            std::printf("    the textbox over %d rooms: a sprite beside it in %d, behind it in %d\n", drawn, beside, behind);
            CHECK_MSG(beside > 0 && behind > 0, release + ": rooms with a sprite beside the textbox, and with one behind it");
            CloseBox(pass);
        }

        // The rooms the colour frames are drawn in
        std::vector<uint16_t> ColourRooms(Pass& pass)
        {
            std::vector<uint16_t> rooms;
            const auto add = [&rooms](std::optional<uint16_t> room) {
                if (room && std::find(rooms.begin(), rooms.end(), *room) == rooms.end())
                {
                    rooms.push_back(*room);
                }
            };
            constexpr uint16_t LAVA = 524;
            if (assets->GetRoomCount() > LAVA)
            {
                add(LAVA);
            }
            std::optional<uint16_t> shop, church, line3;
            auto state = MakeNewGame(*assets);
            auto session = NewSession(pass, state);
            for (std::size_t r = 0; r < assets->GetRoomCount() && !(shop && church && line3); ++r)
            {
                const auto room = static_cast<uint16_t>(r);
                try
                {
                    if (!shop && assets->GetShopRecord(room))
                    {
                        shop = room;
                    }
                    const RoomGraphics graphics = assets->GetRoom(room);
                    if (!church && graphics.info.display_name.find("Church") != std::string::npos)
                    {
                        church = room;
                    }
                    if (!line3)
                    {
                        session->Enter(graphics, FindPlayerStart(graphics), RoomSession::EnterMode::DEBUG);
                        const auto& palettes = session->GetEntities().GetPalettes();
                        if (std::any_of(palettes.begin(), palettes.end(), [](const RoomEntities::Palette& p) { return p.undarkened != 0; }))
                        {
                            line3 = room;
                        }
                    }
                }
                catch (const std::exception&)
                {
                    session->Leave();
                }
            }
            add(shop);
            add(church);
            add(line3);
            return rooms;
        }

        void ColourFrames(Pass& pass, const std::vector<uint16_t>& rooms)
        {
            for (const uint16_t room : rooms)
            {
                auto state = MakeNewGame(*assets);
                auto session = NewSession(pass, state);
                EnterRoom(pass, *session, *state, room, std::nullopt, RoomSession::EnterMode::DEBUG);
                const std::string name = "colours" + std::to_string(room);
                PrintLine(pass);
                for (int darkness = -7; darkness <= 7; ++darkness)
                {
                    for (const bool whole : {false, true})
                    {
                        if (darkness == 0 && whole)
                        {
                            continue;
                        }
                        Colour(pass, {}, darkness, whole);
                        Shot(pass, name + " dark" + std::to_string(darkness) + (whole ? " whole" : ""), session.get(), state.get());
                    }
                }
                using Id = VisualEffect::Id;
                for (const Id id : {Id::PAD, Id::TREE_OUT, Id::BLACK, Id::WHITE, Id::RED, Id::NOLE_OUT, Id::NOLE_IN})
                {
                    VisualEffect effect;
                    GameRandom random;
                    effect.Start(id);
                    const int duration = VisualEffect::IsFlash(id) ? 1 : VisualEffect::Duration(id);
                    const int every = std::max(1, duration / 12);
                    for (int frame = 0; frame < duration; ++frame)
                    {
                        if (!VisualEffect::IsFlash(id))
                        {
                            effect.Tick(random);
                        }
                        // (And the Nole warp's Kazalt pairs, more often while they show)
                        if (frame % every == 0 || (effect.KazaltIndex() && frame % 29 == 0))
                        {
                            if (own_colours && effect.KazaltIndex())
                            {
                                continue; // (Written to named slots)
                            }
                            Colour(pass, effect, 0, false);
                            Shot(pass, name + " effect" + std::to_string(static_cast<int>(id)) + " f" + std::to_string(frame), session.get(),
                                 state.get());
                        }
                    }
                    // A flash with a fade (the dim and the flash together)
                    if (VisualEffect::IsFlash(id))
                    {
                        Colour(pass, effect, 3, true);
                        Shot(pass, name + " effect" + std::to_string(static_cast<int>(id)) + " dark3", session.get(), state.get());
                    }
                }
                Colour(pass, {}, 0, false);
                CloseBox(pass);
            }
        }

        // The lava room's colours as its palette animation steps them, and the entities' frames
        void SessionFrames(Pass& pass, uint16_t room, int ticks, int every, const std::string& name)
        {
            auto state = MakeNewGame(*assets);
            auto session = NewSession(pass, state);
            EnterRoom(pass, *session, *state, room, std::nullopt, RoomSession::EnterMode::DEBUG);
            for (int t = 1; t <= ticks; ++t)
            {
                Tick(pass, *session, *state, {});
                if (t % every == 0)
                {
                    Shot(pass, name + " t" + std::to_string(t), session.get(), state.get());
                }
            }
            Colour(pass, {}, 0, false);
        }

        // The player in every sword's and armour's colours
        void PlayerColours(Pass& pass, uint16_t room)
        {
            auto state = MakeNewGame(*assets);
            auto session = NewSession(pass, state);
            EnterRoom(pass, *session, *state, room, std::nullopt, RoomSession::EnterMode::DEBUG);
            const auto layout = assets->GetEquipInventoryLayout();
            std::vector<uint16_t> swords{0}, armours{0};
            for (int column = 0; column < 5; ++column)
            {
                if (!(layout[static_cast<std::size_t>(column)] & InventoryModel::EQUIP_NOTHING))
                {
                    swords.push_back(layout[static_cast<std::size_t>(column)]);
                }
                if (!(layout[static_cast<std::size_t>(5 + column)] & InventoryModel::EQUIP_NOTHING))
                {
                    armours.push_back(layout[static_cast<std::size_t>(5 + column)]);
                }
            }
            for (const uint16_t sword : swords)
            {
                for (const uint16_t armour : armours)
                {
                    pass.view->SetPlayerPalette(assets->GetPlayerPalette(sword, armour));
                    Shot(pass, "player sword" + std::to_string(sword) + " armour" + std::to_string(armour), session.get(), state.get());
                }
            }
            pass.view->SetPlayerPalette(pass.player.palette);
        }

        // The HUD at no, one and full health, under each fade of all 64 colours and the Nole warp's
        // whitening
        void HudFrames(Pass& pass, uint16_t room)
        {
            auto state = MakeNewGame(*assets);
            auto session = NewSession(pass, state);
            EnterRoom(pass, *session, *state, room, std::nullopt, RoomSession::EnterMode::DEBUG);
            GameState& shown = *pass.hud_state;
            const GameState saved = shown;
            for (const uint16_t health : {uint16_t{0}, uint16_t{0x100}, shown.max_health})
            {
                shown.health = health;
                for (int darkness = -7; darkness <= 7; ++darkness)
                {
                    Colour(pass, {}, darkness, true);
                    Shot(pass, "hud health" + std::to_string(health) + " dark" + std::to_string(darkness), session.get(), state.get());
                }
                VisualEffect nole;
                GameRandom random;
                nole.Start(VisualEffect::Id::NOLE_OUT);
                for (int frame = 0; frame < VisualEffect::Duration(VisualEffect::Id::NOLE_OUT); ++frame)
                {
                    nole.Tick(random);
                }
                Colour(pass, nole, 0, false);
                Shot(pass, "hud health" + std::to_string(health) + " nole", session.get(), state.get());
            }
            shown = saved;
            Colour(pass, {}, 0, false);
        }

        // A scenario's start: the room, the player there, the state as given; then its input
        struct Staged
        {
            uint16_t room = 0;
            int cx = 0, cy = 0, z = 0;
            Facing facing = Facing::SOUTH_WEST;
            std::optional<uint16_t> sword;
            std::optional<uint16_t> sword_charge;
            std::optional<uint16_t> health;
            std::optional<uint16_t> seed;
            int frames = 0;
            std::vector<int> press_a;  // The frames A is pressed on
            int first_shot = 0, every = 1;
        };

        void StagedFrames(Pass& pass, const Staged& staged, const std::string& name)
        {
            auto state = MakeNewGame(*assets);
            if (staged.sword)
            {
                state->equipped[GameState::SWORD] = *staged.sword;
            }
            if (staged.sword_charge)
            {
                state->transient.sword_charge = *staged.sword_charge;
            }
            if (staged.health)
            {
                state->health = state->max_health = *staged.health;
            }
            auto session = NewSession(pass, state);
            if (staged.seed)
            {
                session->GetRandom().SetSeed(*staged.seed);
            }
            const auto [sword, armour] = PlayerPaletteItems(*state);
            pass.view->SetPlayerPalette(assets->GetPlayerPalette(sword, armour));
            EnterRoom(pass, *session, *state, staged.room,
                      EntityPosition{staged.cx >> 4, staged.cy >> 4, staged.cx & 15, staged.cy & 15, staged.z, staged.facing},
                      RoomSession::EnterMode::GAME);
            for (int frame = 0; frame < staged.frames; ++frame)
            {
                Joypad pad;
                pad.a = std::find(staged.press_a.begin(), staged.press_a.end(), frame) != staged.press_a.end();
                Tick(pass, *session, *state, pad);
                if (frame >= staged.first_shot && (frame - staged.first_shot) % staged.every == 0)
                {
                    Shot(pass, name + " f" + std::to_string(frame), session.get(), state.get());
                }
            }
            Colour(pass, {}, 0, false);
            pass.view->SetPlayerPalette(pass.player.palette);
        }

        // The menu: fading in, the prompt, the Use screen (Detox Grass used up), the Equip screen (the
        // gear not worn dimmed)
        void MenuFrames(Pass& pass)
        {
            InventoryMenu& menu = *pass.menu;
            std::map<uint16_t, int> stock;
            for (const uint8_t id : assets->GetInventoryItems())
            {
                stock[id] = id == 18 ? 0 : 1;
            }
            const auto layout = assets->GetEquipInventoryLayout();
            for (const uint8_t id : layout)
            {
                if (!(id & InventoryModel::EQUIP_NOTHING))
                {
                    stock[id] = 1;
                }
            }
            MenuState state;
            state.quantity = [&stock](uint16_t id) {
                const auto found = stock.find(id);
                return found != stock.end() ? found->second : MenuState::NEVER_CARRIED;
            };
            state.equipped[0] = layout[0] & InventoryModel::EQUIP_NOTHING ? std::nullopt : std::optional<uint16_t>(layout[0]);
            const auto tap = [&menu](Joypad pad) {
                menu.Tick(pad);
                for (int n = 0; n < 16; ++n)
                {
                    menu.Tick({});
                }
            };
            const auto close = [&menu]() {
                for (int n = 0; n < 200 && menu.IsOpen(); ++n)
                {
                    menu.Tick(n % 20 == 0 ? Joypad{.b = true} : Joypad{});
                }
                menu.TakeResult();
            };
            menu.Open(state);
            for (int n = 0; n < InventoryModel::FADE_FRAMES; ++n)
            {
                menu.Tick({});
                if (n % 5 == 0)
                {
                    Shot(pass, "menu fade" + std::to_string(n), nullptr, nullptr, true);
                }
            }
            tap({});
            Shot(pass, "menu prompt", nullptr, nullptr, true);
            tap(Joypad{.a = true});
            frames.seen.menu_use += menu.GetModel().GetPhase() != InventoryModel::Phase::PROMPT;
            Shot(pass, "menu use", nullptr, nullptr, true);
            tap(Joypad{.right = true});
            Shot(pass, "menu use right", nullptr, nullptr, true);
            close();
            menu.Open(state);
            for (int n = 0; n < InventoryModel::FADE_FRAMES; ++n)
            {
                menu.Tick({});
            }
            tap({});
            tap(Joypad{.right = true});
            tap(Joypad{.a = true});
            frames.seen.menu_equip += menu.GetModel().GetPhase() != InventoryModel::Phase::PROMPT;
            Shot(pass, "menu equip", nullptr, nullptr, true);
            tap(Joypad{.down = true});
            Shot(pass, "menu equip down", nullptr, nullptr, true);
            close();
        }

        void All(Pass& pass)
        {
            const auto timed = [](const char* what, auto&& run) {
                const auto start = std::chrono::steady_clock::now();
                run();
                const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
                std::printf("    %s: %lld ms\n", what, static_cast<long long>(ms));
            };
            timed("rooms", [&] { Rooms(pass, own_colours ? std::max(stride, 8) : stride); });
            const std::vector<uint16_t> rooms = ColourRooms(pass);
            timed("colours", [&] { ColourFrames(pass, rooms); });
            if (!rooms.empty())
            {
                timed("session", [&] { SessionFrames(pass, rooms.front(), 64, 8, "lava"); });
                timed("player", [&] { PlayerColours(pass, rooms.front()); });
                timed("hud", [&] { HudFrames(pass, rooms.front()); });
            }
            timed("staged", [&] {
                // S-CB11-3's: the Gaia quake in room 179
                Staged quake;
                quake.room = 179;
                quake.cx = 392;
                quake.cy = 264;
                quake.facing = Facing::SOUTH_EAST;
                quake.sword = 4;
                quake.sword_charge = 0x3200;
                quake.frames = 166;
                quake.press_a = {1};
                quake.first_shot = 10;
                quake.every = 6;
                StagedFrames(pass, quake, "quake");
                // S-CB10-1's: a Reaper's fireball burns the player in room 557
                Staged burn;
                burn.room = 557;
                burn.cx = 536;
                burn.cy = 328;
                burn.z = 16;
                burn.facing = Facing::NORTH_WEST;
                burn.health = 0x6300;
                burn.seed = 1;
                burn.frames = 150;
                burn.first_shot = 120;
                burn.every = 2;
                StagedFrames(pass, burn, "burn");
            });
            timed("menu", [&] { MenuFrames(pass); });
        }

        // StartGame's FadeFromBlack, all 64 colours: at each level of it the composition
        // (ApplyColourState) shows the HUD and the textbox as Colour does
        void SessionFade(Pass& pass)
        {
            auto state = MakeNewGame(*assets);
            auto session = NewSession(pass, state);
            const RoomSession::GameStart start = MakeGameStart(*assets, *state);
            session->StartGame(assets->GetRoom(start.room), start);
            PrintLine(pass);
            const auto drawn = [&pass] {
                SDL_Renderer* renderer = pass.graphics->GetRenderer();
                SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
                SDL_RenderClear(renderer);
                pass.ui->dialogue->Draw(renderer);
                pass.ui->hud->Draw(renderer);
                SDL_Surface* read = SDL_RenderReadPixels(renderer, nullptr);
                std::vector<uint8_t> bytes;
                for (int y = 0; read && y < read->h; ++y)
                {
                    const auto* row = static_cast<const uint8_t*>(read->pixels) + static_cast<std::ptrdiff_t>(y) * read->pitch;
                    bytes.insert(bytes.end(), row, row + static_cast<std::ptrdiff_t>(read->w) * SDL_BYTESPERPIXEL(read->format));
                }
                SDL_DestroySurface(read);
                return bytes;
            };
            std::set<int> levels;
            for (int frame = 0; frame < 20 && (frame == 0 || session->GetDarkness() != 0); ++frame)
            {
                const int level = session->GetDarkness();
                levels.insert(level);
                Colour(pass, session->GetTransition(), level, true);
                const auto direct = drawn();
                Colour(pass, {}, 0, false);
                const auto lit = drawn();
                frame_parts::ApplyColourState(*pass.view, *session, pass.ui->hud.get(), pass.ui->dialogue.get());
                const auto composed = drawn();
                CHECK_MSG(!composed.empty() && composed == direct && composed != lit,
                          "StartGame's fade at level " + std::to_string(level) + ": the HUD and the textbox darkened with it");
                session->OnTick({});
            }
            CHECK_MSG(levels == std::set<int>({1, 2, 3, 4, 5, 6, 7}), "StartGame's fade, level by level");
            Colour(pass, {}, 0, false);
        }

        // The view a scene holds (the Einstein Whistle's post-use, a cutscene that writes the player's
        // place): FrameSprites::Show keeps it where it was, not on the player
        void HeldView(Pass& pass, uint16_t room)
        {
            auto state = MakeNewGame(*assets);
            auto session = NewSession(pass, state);
            EnterRoom(pass, *session, *state, room, std::nullopt, RoomSession::EnterMode::DEBUG);
            sprites.Show(*pass.view, *session, state.get(), assets.get());
            const auto before = DrawRoom(pass, false);
            const EntityPosition at = session->GetPlayer().GetPosition();
            session->GetItemWorld().RoomLoads()->SetPlayerCell(static_cast<uint8_t>(at.x + 2), static_cast<uint8_t>(at.y));
            sprites.Show(*pass.view, *session, state.get(), assets.get());
            CHECK_MSG(!before.empty() && DrawRoom(pass, false) == before, "room " + std::to_string(room) + ": the held view");
            const PixelPosition moved = session->GetPlayer().GetAnchor();
            pass.view->CentreOn(moved.x, moved.y);
            CHECK_MSG(DrawRoom(pass, false) != before, "room " + std::to_string(room) + ": the player's would show otherwise");
        }

        // The Destel church's Spell Book (Room736) run in a session, its set piece as a cutscene's
        // dialogue: on a frame of its ripple FrameSprites::Show moves the room's rows by the session's
        // wave, its line 104 where the view has the player's anchor, smoothly between the game's rows
        // (a pass of more than one output pixel to a game pixel), and no longer once it is over
        void SpellBookRipple(Pass& pass, const std::string& release)
        {
            namespace D = Landstalker::Dialogue;
            constexpr int SCREEN_ANCHOR_Y = 104, FRAMES = 1100;
            auto state = MakeNewGame(*assets);
            auto session = NewSession(pass, state);
            auto scripts = std::make_shared<D::DialogueData>(assets->GetDialogue());
            D::Statement piece, back;
            piece.kind = D::Statement::Kind::SPELLBOOK;
            back.kind = D::Statement::Kind::RETURN;
            scripts->cutscene_functions.push_back(D::Function{"Ripple", {piece, back}, "", std::nullopt});
            scripts->cutscenes.at(0) = D::Action::Jump("Ripple");
            session->SetDialogue(scripts, {}, {});
            session->SetScriptText(&pass.ui->dialogue->GetPrinter());
            auto cutscenes = std::make_shared<Landstalker::Cutscenes::CutsceneSet>(assets->GetCutscenes());
            cutscenes->cutscenes.at(0) =
                Landstalker::Cutscenes::FromYaml("Index: 0\nDo:\n  - dialogue: 0\n", Landstalker::Cutscenes::FileName(0));
            session->SetCutscenes(cutscenes);
            EnterRoom(pass, *session, *state, 736, std::nullopt, RoomSession::EnterMode::DEBUG);
            const auto shown = [&]
            {
                sprites.Show(*pass.view, *session, state.get(), assets.get());
                return DrawRoom(pass, false);
            };
            const auto still = shown();
            std::string why;
            auto run = session->TalkCutscene(0, false, {}, why);
            CHECK_MSG(static_cast<bool>(run), release + ": the Spell Book as a cutscene's dialogue: " + why);
            ActionSequence::Frame frame;
            int ripple = 0, drawn = 0;
            for (int k = 0; run && k < FRAMES && run(Joypad{}, frame); ++k)
            {
                const auto& wave = session->GetScreenWave();
                ripple += wave.has_value();
                if (!wave || ripple % 240 != 120) // Four of its frames
                {
                    continue;
                }
                ++drawn;
                const std::string at = release + ": the Spell Book's frame " + std::to_string(wave->frame);
                const auto rippled = shown();
                // The row of the view the player's anchor is on: its middle, which the camera keeps them in
                const int height = static_cast<int>(pass.view->GetViewHeight()), anchor = height / 2;
                RoomView::RowWarp warp;
                for (int row = 0; row < height; ++row)
                {
                    warp.offsets.push_back(wave->Offset(SCREEN_ANCHOR_Y + row - anchor));
                }
                const auto with = [&](bool smooth)
                {
                    warp.smooth = smooth;
                    pass.view->SetRowWarp(warp);
                    return DrawRoom(pass, false);
                };
                CHECK_MSG(!rippled.empty() && rippled != still, at + " ripples");
                CHECK_MSG(rippled == with(true), at + ": its rows by the wave, from the player's");
                CHECK_MSG(rippled != with(false), at + ": smoothly");
            }
            CHECK_MSG(ripple == 960 && drawn == 4, release + ": " + std::to_string(ripple) + " frames of ripple, " + std::to_string(drawn) + " drawn");
            CHECK_MSG(shown() == still, release + ": the Spell Book over, the room still");
        }

        // Mummies' scripts that start cutscene 0 (EffectFrames') and 227 (CSA_00E3: LoadMagicSwordEffect)
        static constexpr uint16_t STARTS_0 = 14, STARTS_227 = 15;
        static ArchiveOverlay::Changes EffectScripts(ArchiveOverlay::Changes changes)
        {
            for (const auto& [script, cutscene] : {std::pair{STARTS_0, 0}, {STARTS_227, 227}})
            {
                const std::string name = "Behaviour0" + std::to_string(script);
                changes["entities/behaviours/" + name + ".yaml"] = "Index: " + std::to_string(script) + "\nName: \"" + name +
                    "\"\nScript:\n- Pause: {Ticks: 2}\n- StartLoCutscene: {Cutscene: " + std::to_string(cutscene) + "}\n- Pause: {Ticks: 60}\n";
            }
            return changes;
        }

        // What the game does to the colours in a session, each scene's shots on the frames that show it
        // (Run's archive has EffectScripts')
        void EffectFrames(Pass& pass)
        {
            namespace D = Landstalker::Dialogue;
            struct Scene
            {
                std::string name;
                uint16_t room;
                EntityPosition at;
                std::set<int> shots;
                std::optional<D::Statement> piece;     // Cutscene 0's dialogue
                std::optional<D::Statement> then = {}; // And after it
                std::optional<uint16_t> script = {};   // Of a mummy put in the room
                std::function<void(GameState&)> before = {}, loaded = {}; // The room's load
                std::function<Joypad(GameState&, int)> frame = {};
                // The session in the effect, on each of the shots but the first and the last, which are before and after it
                std::function<bool(const RoomSession&)> shows = {};
            };
            const auto set_piece = [](D::Statement::Kind kind, bool flag = false)
            {
                D::Statement piece;
                piece.kind = kind;
                piece.flag = flag;
                return piece;
            };
            const auto place = [](int cx, int cy, int z, Facing facing) { return EntityPosition{cx >> 4, cy >> 4, cx & 15, cy & 15, z, facing}; };
            const EntityPosition room1 = place(392, 392, 32, Facing::NORTH_EAST);
            const auto toned = [](const RoomSession& session) { return !session.GetShownPalette().tone.Identity(); };
            const auto both_toned = [&](const RoomSession& session) { return toned(session) && session.GetPlayerPaletteFx(pass.player.palette); };
            std::vector<Scene> scenes;
            // S-CB5-1's: a step's hit
            scenes.push_back({"poison", 1, place(392, 392, 32, Facing::SOUTH_WEST), {0, 1, 2}, {}});
            scenes.back().before = [](GameState& state) { state.status = 1; };
            scenes.back().loaded = [](GameState& state)
            {
                state.transient.combat.poison_steps = 0x7F;
                state.transient.combat.poison_hits_left = 8;
            };
            scenes.back().frame = [](GameState&, int) { return Joypad{.down = true, .left = true}; };
            scenes.back().shows = toned;
            scenes.push_back({"no money", 1, room1, {0, 6, 12, 18, 24, 39}, set_piece(D::Statement::Kind::NO_MONEY, true), set_piece(D::Statement::Kind::NO_MONEY, false)});
            scenes.back().shows = toned;
            scenes.push_back({"cure", 1, room1, {0, 10, 20, 34, 40, 79}, set_piece(D::Statement::Kind::CURE_PALETTE)});
            scenes.back().shows = both_toned;
            scenes.push_back({"spell book", 1, room1, {0, 10, 15, 120, 500, 900, 1099}, set_piece(D::Statement::Kind::SPELLBOOK)});
            scenes.back().shows = [&](const RoomSession& session) { return toned(session) && !session.GetPlayerPaletteFx(pass.player.palette); };
            // L-LANTERN-LIT's
            scenes.push_back({"lit", 368, place(328, 488, 0, Facing::SOUTH_WEST), {0, 10}, {}});
            scenes.back().before = [](GameState& state) { state.flags.Set(0x1F0); };
            // F-REVIVE's
            scenes.push_back({"friday", 1, room1, {100, 114, 115, 116, 117, 150}, {}});
            scenes.back().frame = [](GameState& state, int frame)
            {
                friday::State& friday = state.transient.friday;
                if (frame == 0)
                {
                    friday::Start(friday, 0x01, 0x11);
                }
                if (frame == 60 || frame == 145)
                {
                    friday::Start(friday, friday.current, frame == 60 ? 0x41 : 0x31);
                }
                return Joypad{};
            };
            // S-CB11-8's
            if (!own_colours)
            {
                scenes.push_back({"sword tiles", 1, room1, {1, 2, 3, 11}, {}});
                scenes.back().script = STARTS_227;
            }
            for (const Scene& scene : scenes)
            {
                auto state = MakeNewGame(*assets);
                if (scene.before)
                {
                    scene.before(*state);
                }
                auto session = NewSession(pass, state);
                std::vector<RoomEntity> mummy;
                if (scene.piece)
                {
                    auto scripts = std::make_shared<D::DialogueData>(assets->GetDialogue());
                    std::vector<D::Statement> pieces{*scene.piece};
                    if (scene.then)
                    {
                        pieces.push_back(*scene.then);
                    }
                    pieces.push_back(set_piece(D::Statement::Kind::RETURN));
                    scripts->cutscene_functions.push_back(D::Function{"Piece", pieces, "", std::nullopt});
                    scripts->cutscenes.at(0) = D::Action::Jump("Piece");
                    session->SetDialogue(scripts, {}, {});
                    session->SetScriptText(&pass.ui->dialogue->GetPrinter());
                    auto cutscenes = std::make_shared<Landstalker::Cutscenes::CutsceneSet>(assets->GetCutscenes());
                    cutscenes->cutscenes.at(0) =
                        Landstalker::Cutscenes::FromYaml("Index: 0\nDo:\n  - dialogue: 0\n", Landstalker::Cutscenes::FileName(0));
                    session->SetCutscenes(cutscenes);
                }
                if (scene.piece || scene.script)
                {
                    RoomEntity& entity = mummy.emplace_back();
                    entity.type = 35;
                    entity.position = place(392, 344, 32, Facing::SOUTH_WEST);
                    entity.palette = 1;
                    entity.behaviour = scene.script.value_or(STARTS_0);
                }
                EnterRoom(pass, *session, *state, scene.room, scene.at, RoomSession::EnterMode::GAME, mummy);
                if (scene.loaded)
                {
                    scene.loaded(*state);
                }
                for (int frame = 0; frame <= *scene.shots.rbegin(); ++frame)
                {
                    Tick(pass, *session, *state, scene.frame ? scene.frame(*state, frame) : Joypad{});
                    if (!scene.shots.count(frame))
                    {
                        continue;
                    }
                    const std::string name = scene.name + " f" + std::to_string(frame);
                    Shot(pass, name, session.get(), state.get());
                    if (scene.shows)
                    {
                        const bool within = frame != *scene.shots.begin() && frame != *scene.shots.rbegin();
                        CHECK_MSG(scene.shows(*session) == within, pass.prefix + " " + name + (within ? ": in the effect" : ": not in the effect"));
                    }
                }
                Colour(pass, {}, 0, false);
                pass.view->SetPlayerPalette(pass.player.palette);
            }
        }

        std::map<std::string, SDL_Surface*> shots;

    private:
        std::shared_ptr<const AssetSource> assets;
        // The archive's sound bank, parsed once for the sessions' clocks
        std::shared_ptr<const ClockBank> clock_bank;
        const DefaultAssets& defaults;
        Frames& frames;
        // The sound driver's clock, as main.cpp's (silent)
        std::unique_ptr<MusicClock> clock;

    public:
        frame_parts::FrameSprites sprites;
    };

    std::map<std::string, std::string> ReadGolden(const std::string& path)
    {
        std::map<std::string, std::string> golden;
        std::ifstream in(path);
        std::string line;
        while (std::getline(in, line))
        {
            if (line.empty() || line[0] == '#')
            {
                continue;
            }
            const auto space = line.rfind(' ');
            if (space != std::string::npos)
            {
                golden[line.substr(0, space)] = line.substr(space + 1);
            }
        }
        return golden;
    }

    // Compare (or write) a release's frames against its golden file (own_colours: those drawn); the keys
    // that differ
    std::set<std::string> Compare(const Frames& frames, const std::string& path, const std::string& what)
    {
        std::set<std::string> differing;
        if (write_golden)
        {
            std::ofstream out(path);
            out << "# vanilla_frames_test's golden: each frame's FNV-1a-64 (tests/limits/VanillaFrames.cpp)\n";
            for (const auto& [key, hash] : frames.hashes)
            {
                out << key << ' ' << hash << '\n';
            }
            CHECK_MSG(static_cast<bool>(out), "written: " + path);
            std::printf("  %s: %zu frames written to %s\n", what.c_str(), frames.hashes.size(), path.c_str());
            return differing;
        }
        const auto golden = ReadGolden(path);
        CHECK_MSG(!golden.empty(), "golden file read: " + path);
        std::size_t same = 0;
        for (const auto& [key, hash] : frames.hashes)
        {
            const auto found = golden.find(key);
            if (found == golden.end() || found->second != hash)
            {
                differing.insert(key);
                CHECK_MSG(false, what + " " + key + ": " + hash + (found == golden.end() ? " (not in the golden file)" : " vs " + found->second));
            }
            else
            {
                ++same;
            }
        }
        CHECK_MSG(golden.size() == frames.hashes.size() || own_colours,
                  what + ": " + std::to_string(frames.hashes.size()) + " frames drawn, " + std::to_string(golden.size()) + " in the golden file");
        std::printf("  %s: %zu of %zu frames as the golden file's\n", what.c_str(), same, frames.hashes.size());
        return differing;
    }

    void RunRelease(const std::string& release, const std::string& archive, const DefaultAssets& defaults)
    {
        std::printf("%s%s: %s\n", release.c_str(), own_colours ? " in own colours" : "", archive.c_str());
        const ArchiveOverlay::Changes changes = own_colours ? image_changes::OwnColourArchive(ZipFiles(archive)) : ArchiveOverlay::Changes{};
        const std::shared_ptr<const AssetSource> assets = own_colours ? ArchiveOverlay::Open(archive, changes) : OpenAssetSource(archive);
        if (own_colours)
        {
            constexpr int OWN_5 = OwnColours::FIRST + 5; // (One of the lines' and the sheets')
            const RoomGraphics lava = assets->GetRoom(524);
            CHECK_MSG(lava.own.Has(OWN_5) && lava.palette.own.Has(OWN_5) && assets->GetSprite(frame_parts::PLAYER_GRAPHIC).own.Has(OWN_5) &&
                          assets->GetPlayerPalette(0, 0).own.Has(OWN_5) && !assets->GetTileImages("StatusBarGfx", AllowedColours::RGB).own.Empty(),
                      release + ": redrawn in own colours");
        }
        const std::shared_ptr<const ClockBank> clock_bank = ReadClockBank(assets->GetSoundBank());
        const std::string what = own_colours ? release + " own" : release;
        const std::string base = (std::filesystem::path(golden_dir) / ("vanilla_frames_" + Lower(release))).string();
        {
            Frames frames;
            Run run(assets, clock_bank, defaults, frames);
            for (const bool indexed : {false, true})
            {
                std::printf("  %s textures\n", indexed ? "8-bit" : "32-bit");
                run.sprites = frame_parts::FrameSprites{};
                const auto pass = run.MakePass(320, 224, indexed, indexed ? "8" : "32");
                run.All(*pass);
                if (!indexed && !own_colours)
                {
                    run.SessionFade(*pass);
                    run.HeldView(*pass, 564);
                }
                run.sprites = frame_parts::FrameSprites{};
            }
            // That the frames show what they're for (the 32-bit pass's)
            CHECK_MSG(frames.seen.friday > 0, release + ": Friday drawn");
            CHECK_MSG(frames.seen.debris > 0, release + ": the quake's debris drawn");
            CHECK_MSG(frames.seen.overlay > 0, release + ": a hit overlay drawn");
            CHECK_MSG(frames.seen.textbox > 0, release + ": the textbox up");
            CHECK_MSG(frames.seen.menu_use > 0 && frames.seen.menu_equip > 0, release + ": the menu's Use and Equip screens");
            std::printf("  seen: Friday %d, debris %d, overlays %d, textbox %d; %d 8-bit frames with a mirrored sprite skipped\n",
                        frames.seen.friday, frames.seen.debris, frames.seen.overlay, frames.seen.textbox, frames.seen.skipped_mirrored);
            run.SaveShots(Compare(frames, base + ".txt", what), Lower(what));
        }
        {
            Frames frames;
            Run run(ArchiveOverlay::Open(archive, Run::EffectScripts(changes)), clock_bank, defaults, frames);
            for (const bool indexed : {false, true})
            {
                run.sprites = frame_parts::FrameSprites{};
                const auto pass = run.MakePass(320, 224, indexed, indexed ? "8" : "32");
                run.EffectFrames(*pass);
                run.sprites = frame_parts::FrameSprites{};
            }
            run.SaveShots(Compare(frames, base + "_effects.txt", what + " effects"), Lower(what) + "_effects");
        }
        if (own_colours)
        {
            return;
        }
        {
            // Wide: the rooms with the textbox up, in a view wider than the game's
            Frames frames;
            Run run(assets, clock_bank, defaults, frames);
            const auto pass = run.MakePass(480, 224, false, "wide");
            const auto start = std::chrono::steady_clock::now();
            run.Rooms(*pass, std::max(stride, 8));
            run.TextboxOverRoom(*pass, std::max(stride, 8), release);
            std::printf("    wide rooms: %lld ms\n",
                        static_cast<long long>(
                            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count()));
            run.sprites = frame_parts::FrameSprites{};
            run.SaveShots(Compare(frames, base + "_wide.txt", release + " wide"), Lower(release));
        }
        {
            // Wider and taller than the game's, two output pixels to a game pixel; no golden
            Frames frames;
            Run run(assets, clock_bank, defaults, frames);
            const auto pass = run.MakePass(960, 672, false, "ripple");
            run.SpellBookRipple(*pass, release);
            run.sprites = frame_parts::FrameSprites{};
        }
    }
}

int main(int argc, char* argv[])
{
    std::vector<std::pair<std::string, std::string>> archives;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--golden" && i + 1 < argc)
        {
            golden_dir = argv[++i];
        }
        else if (arg == "--out" && i + 1 < argc)
        {
            out_dir = argv[++i];
        }
        else if (arg == "--stride" && i + 1 < argc)
        {
            stride = std::max(1, std::atoi(argv[++i]));
        }
        else if (arg == "--write")
        {
            write_golden = true;
        }
        else if (const auto eq = arg.find('='); eq != std::string::npos)
        {
            archives.emplace_back(arg.substr(0, eq), arg.substr(eq + 1));
        }
        else
        {
            std::fprintf(stderr, "usage: vanilla_frames_test --golden DIR [--write] [--out DIR] [--stride N] RELEASE=ARCHIVE...\n");
            return 2;
        }
    }
    if (golden_dir.empty() || archives.empty())
    {
        std::fprintf(stderr, "usage: vanilla_frames_test --golden DIR [--write] [--out DIR] [--stride N] RELEASE=ARCHIVE...\n");
        return 2;
    }
    if (!out_dir.empty())
    {
        std::filesystem::create_directories(out_dir);
    }
    // The engine's logs (a room's sprite that can't be shown, say) aren't the test's
    SDL_SetLogPriorities(SDL_LOG_PRIORITY_ERROR);
    const DefaultAssets defaults = LoadDefaultAssets(ENGINE_ASSETS_DIR);
    for (const auto& [release, archive] : archives)
    {
        for (const bool own : {false, true})
        {
            if (own && write_golden)
            {
                continue;
            }
            own_colours = own;
            try
            {
                RunRelease(release, archive, defaults);
            }
            catch (const std::exception& e)
            {
                CHECK_MSG(false, release + ": " + e.what());
            }
        }
    }
    std::printf("%d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
