#ifndef _TESTS_PLAYBACK_FIXTURE_H_
#define _TESTS_PLAYBACK_FIXTURE_H_

// The input playback of the US release (its entities/input_playback.yaml: InputPlayback's 612 bytes,
// the same in all six releases, and the uses its code has), as a fixture of the tests that make
// their own rooms: the doors walk the player with its sequences 0-3.

#include "InputPlaybackRules.h"

#include <cstdint>
#include <iterator>
#include <string>

inline InputPlaybackRules MakeInputPlayback()
{
    static const char* const BYTES =
        "0A12800511800911800612800A1105028005110A02800911060280061109028000818000FE800A510081800A1100FE80"
        "062000FE800503800A2900FE8006250021800921002109390A0900090A09800A2000FE80400100FE8010010941800939"
        "100109498009911001092100FE8009390A09002880062905410621052910010914100109141001091410010914100109"
        "1409190A1109118009190A5110010924100109141001091410010914100109198009090A2106A905398005390041800A"
        "31800A1100FE800636051900FE800009052109410A0900FE80052009291001090C050C060200FE801001051A06094002"
        "800A1400FE8009081001052100FE80099110010921051900FE80099110010921052100FE800A0200020A0200020A0200"
        "020A0200020A11003180060900FE80060900FE800A1900028006310A0900FE80050900FE80061900FE800A09061100FE"
        "8000190A0909090A2109310A1100FE800929054909290509090600FE80058900D90569100105311001053100FE800610"
        "0021100106180021100106040A14060C002110010608057C060100851001061000E01001062800F000100A0400501001"
        "0A0C0610008106041001060C0A0806040020100106120A08060A002010010603055C00FE800514001040010510100105"
        "180010400105081001052000104001050C00704001001005080010400100201001060C050800101001090C0508001010"
        "01050B001010010003050B00104001002000FE80006005C800FE800628050800FE80100106180A700650051800FE800A"
        "1000FE800909800A0980060980050980050D00FE8009081001092000FE800A1100FE80FF";
    const std::string hex = BYTES;
    const auto byte = [&hex](std::size_t i) { return static_cast<uint8_t>(std::stoi(hex.substr(i * 2, 2), nullptr, 16)); };
    InputPlaybackRules rules;
    InputPlaybackRules::Sequence sequence;
    // Each step's buttons and timer, each sequence ended by $80, then the $FF pad (no step's byte is
    // either)
    for (std::size_t i = 0; byte(i) != 0xFF;)
    {
        if (byte(i) == 0x80)
        {
            rules.sequences.push_back(sequence);
            sequence = {};
            ++i;
            continue;
        }
        sequence.steps.push_back({byte(i), byte(i + 1)});
        i += 2;
    }
    const char* const names[] = {"DoorSE", "DoorNW", "DoorNE", "DoorSW", "RecoilNW", "RecoilSE", "RecoilSW", "RecoilNE",
                                 "Collapse", "Lock"};
    for (std::size_t k = 0; k < std::size(names); ++k)
    {
        rules.sequences[k].name = names[k];
    }
    rules.doors = {2, 0, 3, 1};
    rules.door_warp_timer = 2;
    rules.ice = {54, 55, 56, 57};
    rules.recoil = {7, 5, 6, 4};
    rules.death = rules.gola_stun = rules.stone_warrior_stun = 8;
    rules.lock = rules.rescue_lock = 9;
    return rules;
}

#endif // _TESTS_PLAYBACK_FIXTURE_H_
