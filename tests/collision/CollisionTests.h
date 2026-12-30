#ifndef _TESTS_COLLISION_TESTS_H_
#define _TESTS_COLLISION_TESTS_H_

#include <cstdint>

// Each returns 0 if all its checks passed
int RunUnits();                          // Units.cpp: hand-made cases, no archive
int RunLongLists(long cases, uint64_t seed); // LongLists.cpp: lists past the game's 15 sprites
int RunFuzz(long cases, uint64_t seed);  // Fuzz.cpp: every routine against the reference model

#endif // _TESTS_COLLISION_TESTS_H_
