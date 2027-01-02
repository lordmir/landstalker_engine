cmake_minimum_required(VERSION 3.16)

# The game state, free of SDL and of the asset loader (whose StateRules.h data it fills)
add_subdirectory(state)

# What conditions and scripts read of the game (world::World), and the Lua host (docs/lua_api.md),
# which the asset loader checks the archive's lua/ with
add_subdirectory(world)
add_subdirectory(script)
# The WaitForCondition conditions' evaluator, over that World
add_subdirectory(conditions)

# The asset loader, shared with extract_assets
add_subdirectory(assets)
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE dds520_assets)

target_include_directories(${CMAKE_PROJECT_NAME}
    PRIVATE 
        .
)

# dds520_core: the game's rooms, the player and the sprites in them, their effects and the menus'
# logic, free of SDL (nothing here draws or plays), so the tests (tests/) can run them without a
# window. Linked by the engine and its tests.
add_library(dds520_core STATIC
    ActionSequence.cpp
    DebugMenu.cpp
    dialogue/GlyphPlotter.cpp
    dialogue/ScriptRunner.cpp
    dialogue/SpellBookEffect.cpp
    dialogue/TextPrinter.cpp
    boot/BootSequence.cpp
    boot/Logo.cpp
    boot/TitleScreen.cpp
    cutscenes/ScriptedCutsceneDialogue.cpp
    cutscenes/CutsceneRunner.cpp
    combat/Faint.cpp
    combat/EnemyDamage.cpp
    combat/PlayerDamage.cpp
    combat/Status.cpp
    combat/Spawn.cpp
    combat/Quake.cpp
    combat/ScreenShake.cpp
    ControllerEntropy.cpp
    ControllerPlayback.cpp
    EntityPlacement.cpp
    friday/Friday.cpp
    GameStart.cpp
    InventoryModel.cpp
    items/ItemUseRunner.cpp
    LoadScreenModel.cpp
    PaletteAnimator.cpp
    PaletteOps.cpp
    Player.cpp
    PlayerAnimation.cpp
    RoomEntities.cpp
    SpriteFrame.cpp
    EntityBehaviours.cpp
    BehaviourCarry.cpp
    BehaviourCommands.cpp
    BehaviourStateCommands.cpp
    BehaviourConditions.cpp
    BehaviourPlayback.cpp
    PlaybackGuard.cpp
    PlayerActions.cpp
    TickJournal.cpp
    EngineWorld.cpp
    LuaConditions.cpp
    RoomExits.cpp
    RoomCutscenes.cpp
    RoomDialogue.cpp
    RoomSession.cpp
    saves/SaveFile.cpp
    saves/Saver.cpp
    saves/SaveStore.cpp
    SessionSounds.cpp
    SoundQueue.cpp
    rooms/RoomActions.cpp
    rooms/SpawnWorld.cpp
    screens/Fade.cpp
    screens/IslandMap.cpp
    screens/IslandMapLabel.cpp
    screens/Lithograph.cpp
    screens/Screen.cpp
    SpriteCollision.cpp
    SpriteGraphics.cpp
    SpriteOrder.cpp
    TileAnimator.cpp
    VisualEffect.cpp
)
target_include_directories(dds520_core PUBLIC .)
target_link_libraries(dds520_core PUBLIC dds520_assets dds520_state dds520_conditions)
if(NOT MSVC)
    target_compile_options(dds520_core PRIVATE -Wall -Wextra)
endif()
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE dds520_core)

# dds520_clock: the sound driver as the game's code waits on it (MusicClock: a silent Cube driver),
# free of SDL: the engine's, and the scenario harness's
add_library(dds520_clock STATIC DriverClock.cpp)
target_include_directories(dds520_clock PUBLIC .)
target_link_libraries(dds520_clock PUBLIC dds520_assets PRIVATE cube_audio_driver)
# (The driver's own headers: DriverClock.cpp keeps the bank parsed, which the public one can't)
target_include_directories(dds520_clock SYSTEM PRIVATE $<TARGET_PROPERTY:cube_audio_driver,INCLUDE_DIRECTORIES>)
if(NOT MSVC)
    target_compile_options(dds520_clock PRIVATE -Wall -Wextra)
endif()
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE dds520_clock)

target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    Audio.cpp
    Utils.cpp
    RoomLayers.cpp
    RoomView.cpp
    ImageTexture.cpp
    ScreenView.cpp
    SessionSprites.cpp
    FrameParts.cpp
    VirtualPad.cpp
    DefaultAssets.cpp
    DialogueBox.cpp
    PreferencesFolder.cpp
    RomProvider.cpp
    ScriptResources.cpp
    Graphics.cpp
    Keyboard.cpp
    Timer.cpp
    Texture.cpp
    Palette.cpp
    Font.cpp
    VarWidthFont.cpp
    TextLabel.cpp
    TextInput.cpp
    UIBox.cpp
    TextBox.cpp
    InputBox.cpp
    Hud.cpp
    InventoryMenu.cpp
    main.cpp
)