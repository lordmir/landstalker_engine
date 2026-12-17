cmake_minimum_required(VERSION 3.16)

# The asset loader, shared with extract_assets
add_subdirectory(assets)
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE dds520_assets)

target_include_directories(${CMAKE_PROJECT_NAME}
    PRIVATE 
        .
)

target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    Audio.cpp
    Utils.cpp
    RoomLayers.cpp
    RoomView.cpp
    VisualEffect.cpp
    EntityPlacement.cpp
    Player.cpp
    RoomExits.cpp
    RoomSession.cpp
    RoomEntities.cpp
    TileAnimator.cpp
    PaletteAnimator.cpp
    PlayerAnimation.cpp
    SpriteGraphics.cpp
    SpriteOrder.cpp
    SpriteCollision.cpp
    VirtualPad.cpp
    DefaultAssets.cpp
    DialogueBox.cpp
    RomProvider.cpp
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