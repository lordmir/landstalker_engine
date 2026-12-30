#ifndef _ENEMY_AI_FILES_H_
#define _ENEMY_AI_FILES_H_

#include "script/ScriptLibrary.h"

#include <string>

class AssetFiles;

// The enemy AI's Lua (entities/enemy_ai/: docs/assets_format.md, docs/lua_api.md's Enemy AI): for
// each module liblandstalker ports (Landstalker::EnemyAi::Modules: ai_common, then the routines),
// <Module>.yaml, its values (read strictly against the module's schema), and <Module>.lua, its body
// (stock when it is liblandstalker's canonical body, line endings aside; else a mod's, logged once
// by the host; one whose "-- ai_api: N" header names a level past the engine's API is refused). Written by the exporter from each ROM's code (and the disassembly's), never by hand.
namespace EnemyAiFiles
{
    constexpr const char* FOLDER = "entities/enemy_ai/";

    // The bodies, in Modules' order, into library.ai_bodies. Throws std::runtime_error naming the
    // file that is missing or isn't right (the archive's enemy AI then stands: ScriptLibrary::ai_error).
    void Read(const AssetFiles& files, script::ScriptLibrary& library);
}

#endif // _ENEMY_AI_FILES_H_
