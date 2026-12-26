// What the codes do in the game (000A9800 compares the typed text, 0007B500..0007B5C0 and 0007BF50 act on it):
// - the unlock codes fill lists of flags in the options object (JetskiGameOptions, at +2B0 of the game object) with 1.
//   The game keeps the player's progress in the same lists and saves them, so a cheat that is on shows a full list
//   while the progress is kept here, and turning it off puts the progress back
// - four codes set a flag each in a small object at +2C0 of the game object, which is never saved
// - the Time Trial codes set the ghost's shape, at +4C of the options object
#include "cheats.h"

#include <algorithm>
#include <iterator>

#include "app/app.h"
#include "kernel/kernel.h"

namespace recomp {

bool g_cheats[kCheats] = {};

namespace {

constexpr uint32_t kGameObject = 0x203304, kOptionsAt = 0x2B0, kFlagsAt = 0x2C0;
constexpr uint32_t kGhostShape = 0x4C;
enum : uint32_t { kShapeUfo = 0, kShapeF18 = 1, kShapeRider = 2 };  // the game starts with the rider

constexpr uint32_t kMaxList = 72;
struct List {
    int cheat;
    uint32_t at, count;
};
constexpr List kLists[] = {
    {kCheatAllStages, 0x74, 46},       // 23 courses, then the same 23 for the hard championship
    {kCheatAllCharacters, 0x12C, 9},
    {kCheatAllEndings, 0x150, 10},
    {kCheatAllWetsuits, 0x734, kMaxList},  // 8 for each of the 9 characters
};
constexpr int kListCount = int(std::size(kLists));

struct Flag {
    int cheat;
    uint32_t at;
};
constexpr Flag kFlags[] = {
    {kCheatMaxPerformance, 0}, {kCheatExpertAi, 4}, {kCheatHardTracksNormalAi, 8}, {kCheatNoKnockOff, 12}};

uint32_t g_progress[kListCount][kMaxList];  // of the lists shown full
bool g_full[kListCount];
int g_depth = 0;  // BeginProgress calls open

uint32_t g_typed_lists[kListCount][kMaxList];  // as the code entry began
uint32_t g_typed_flags[std::size(kFlags)], g_typed_shape;

uint32_t Object(uint32_t at) {
    uint32_t game = kernel::R32(kGameObject);
    return game ? kernel::R32(game + at) : 0;
}

void Read(uint32_t options, int list, uint32_t* to) {
    for (uint32_t i = 0; i < kLists[list].count; i++) to[i] = kernel::R32(options + kLists[list].at + i * 4);
}
void Write(uint32_t options, int list, const uint32_t* from) {
    for (uint32_t i = 0; i < kLists[list].count; i++) kernel::W32(options + kLists[list].at + i * 4, from[i]);
}

void ShowList(uint32_t options, int list, bool full) {
    if (g_full[list] == full) return;
    g_full[list] = full;
    if (full) {
        Read(options, list, g_progress[list]);
        for (uint32_t i = 0; i < kLists[list].count; i++) kernel::W32(options + kLists[list].at + i * 4, 1);
    } else {
        Write(options, list, g_progress[list]);
    }
}

}  // namespace

void SetCheat(int cheat, bool on) {
    if (on && cheat >= kCheatUfo && cheat <= kCheatGhost)
        for (int c = kCheatUfo; c <= kCheatGhost; c++) g_cheats[c] = false;
    g_cheats[cheat] = on;
}

void SyncCheats() {
    if (g_depth) return;
    if (uint32_t options = Object(kOptionsAt)) {
        for (int i = 0; i < kListCount; i++) ShowList(options, i, g_cheats[kLists[i].cheat]);
        kernel::W32(options + kGhostShape,
                    g_cheats[kCheatUfo] ? kShapeUfo : g_cheats[kCheatF18] ? kShapeF18 : kShapeRider);
    }
    if (uint32_t flags = Object(kFlagsAt))
        for (const Flag& f : kFlags) kernel::W32(flags + f.at, g_cheats[f.cheat]);
}

void BeginProgress() {
    if (g_depth++) return;
    if (uint32_t options = Object(kOptionsAt))
        for (int i = 0; i < kListCount; i++) ShowList(options, i, false);
}

void EndProgress() {
    if (!--g_depth) SyncCheats();
}

void ResetCheats() { std::fill(std::begin(g_full), std::end(g_full), false); }

void BeginCodeEntry() {
    BeginProgress();
    uint32_t options = Object(kOptionsAt), flags = Object(kFlagsAt);
    if (!options || !flags) return;
    for (int i = 0; i < kListCount; i++) Read(options, i, g_typed_lists[i]);
    for (size_t i = 0; i < std::size(kFlags); i++) g_typed_flags[i] = kernel::R32(flags + kFlags[i].at);
    g_typed_shape = kernel::R32(options + kGhostShape);
}

void EndCodeEntry() {
    uint32_t options = Object(kOptionsAt), flags = Object(kFlagsAt);
    if (options && flags) {
        bool before[kCheats];
        std::copy(std::begin(g_cheats), std::end(g_cheats), before);
        for (int i = 0; i < kListCount; i++) {
            uint32_t now[kMaxList];
            Read(options, i, now);
            if (std::equal(now, now + kLists[i].count, g_typed_lists[i])) continue;
            Write(options, i, g_typed_lists[i]);
            SetCheat(kLists[i].cheat, true);
        }
        for (size_t i = 0; i < std::size(kFlags); i++)
            if (kernel::R32(flags + kFlags[i].at) != g_typed_flags[i]) SetCheat(kFlags[i].cheat, true);
        uint32_t shape = kernel::R32(options + kGhostShape);
        if (shape != g_typed_shape)
            SetCheat(shape == kShapeUfo ? kCheatUfo : shape == kShapeF18 ? kCheatF18 : kCheatGhost, true);
        if (!std::equal(std::begin(g_cheats), std::end(g_cheats), before)) app::Save();
    }
    EndProgress();
}

}  // namespace recomp
