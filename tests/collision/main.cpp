// collision_tests: src/SpriteCollision against hand-made cases, against itself on lists longer than
// the game's, and against the reference model (tests/reference/game_model.h). Needs no ROM or
// archive.
//
//   collision_tests [--cases N] [--seed S]
//
// N random cases for the fuzz and for the long lists (default 100000), from seed S (default 1).
// Exits 0 if every check passed.

#include "Check.h"
#include "CollisionTests.h"

#include <cstdio>
#include <cstdlib>
#include <string>

int main(int argc, char** argv)
{
    long cases = 100000;
    uint64_t seed = 1;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--cases" && i + 1 < argc)
        {
            cases = std::strtol(argv[++i], nullptr, 10);
        }
        else if (arg == "--seed" && i + 1 < argc)
        {
            seed = std::strtoull(argv[++i], nullptr, 10);
        }
        else
        {
            std::fprintf(stderr, "usage: %s [--cases N] [--seed S]\n", argv[0]);
            return 2;
        }
    }
    int result = RunUnits();
    result |= RunLongLists(cases, seed);
    result |= RunFuzz(cases, seed);
    std::printf("%d checks passed, %d failed\n", check::passed, check::failed);
    return (result != 0 || check::failed != 0) ? 1 : 0;
}
