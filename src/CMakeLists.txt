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
    EntityPlacement.cpp
    InventoryModel.cpp
    PaletteAnimator.cpp
    Player.cpp
    PlayerAnimation.cpp
    RoomEntities.cpp
    EntityBehaviours.cpp
    BehaviourCommands.cpp
    BehaviourStateCommands.cpp
    BehaviourConditions.cpp
    TickJournal.cpp
    EngineWorld.cpp
    LuaConditions.cpp
    RoomExits.cpp
    RoomSession.cpp
    rooms/RoomActions.cpp
    rooms/SpawnWorld.cpp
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

target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    Audio.cpp
    Utils.cpp
    RoomLayers.cpp
    RoomView.cpp
    VirtualPad.cpp
    DefaultAssets.cpp
    DialogueBox.cpp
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
    Bitmap.cpp
    Tileset.cpp
    main.cpp
)