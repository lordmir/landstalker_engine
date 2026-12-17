cmake_minimum_required(VERSION 3.16)

target_include_directories(${CMAKE_PROJECT_NAME}
    PRIVATE 
        .
)

target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    Audio.cpp
    Utils.cpp
    AssetSource.cpp
    AssetFiles.cpp
    ArchiveAssets.cpp
    RomAssets.cpp
    PngReader.cpp
    TileImages.cpp
    RoomLayers.cpp
    RoomView.cpp
    EntityPlacement.cpp
    Player.cpp
    RoomExits.cpp
    RoomSession.cpp
    PlayerAnimation.cpp
    VirtualPad.cpp
    DefaultAssets.cpp
    GameText.cpp
    TextEncoding.cpp
    TextFont.cpp
    RomValidation.cpp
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
    Bitmap.cpp
    Tileset.cpp
    main.cpp
)