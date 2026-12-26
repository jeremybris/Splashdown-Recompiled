// The game's own cheats as on/off settings, switched in the Cheat Codes menu and kept in the settings file.
#pragma once

#include <cstdint>

namespace recomp {

enum Cheat {
    kCheatAllStages,
    kCheatAllCharacters,
    kCheatAllWetsuits,
    kCheatAllEndings,
    kCheatHardTracksNormalAi,
    kCheatExpertAi,
    kCheatMaxPerformance,
    kCheatNoKnockOff,
    kCheatUfo,
    kCheatF18,
    kCheatGhost,
    kCheats
};

extern bool g_cheats[kCheats];

// on or off; the three Time Trial opponents turn each other off
void SetCheat(int cheat, bool on);

// The rest is for the game thread.

// makes the game's state follow g_cheats
void SyncCheats();
// The unlock cheats fill the lists that also hold the player's progress. Between these two calls the lists hold the
// progress alone, for the game code that adds to it, saves it or loads it. Pairs nest.
void BeginProgress();
void EndProgress();
// the game's options object was built anew
void ResetCheats();
// around the game's own code entry screen: a code typed there turns its cheat on
void BeginCodeEntry();
void EndCodeEntry();

}  // namespace recomp
