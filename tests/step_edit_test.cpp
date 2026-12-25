// Step editing check: g++ -std=c++17 -I<sdk>/framework -Isrc tests/step_edit_test.cpp -o step_edit_test -lpthread  (run from the plugin folder)
#include <atomic>
#include <mutex>
#include <memory>
#include <string>
#include <vector>
#include <cstring>
#include <algorithm>
#include "mpc_plugin.h"
#undef MPC_PLUGIN_ENTRY
#define MPC_PLUGIN_ENTRY(x)
#define private public
#include "GlitterBomb.cpp"
#include <cstdio>
static void show (GlitterBomb& g, int d, const char* tag)
{ printf ("%-14s %s  %.32s\n", tag, gb::shortName (d), g.uiPattern.lanes[d]); }
static void hostSet (GlitterBomb& g, int i, float v) { g.set (i, v); g.parameterChanged (i, g.get (i)); }
int main()
{
    GlitterBomb g;
    const int d = 2;   // Tape
    printf ("params %d, bank files %zu\n", g.numParams(), g.files.size());
    show (g, d, "preset");
    hostSet (g, g.firstTie + d, 0.0f); show (g, d, "tie off");
    hostSet (g, g.firstTie + d, 1.0f); show (g, d, "tie on");
    for (int k = 0; k < 16; ++k) hostSet (g, g.firstStep + d * kWindow + k, 0.0f);
    show (g, d, "cleared 1-16");
    hostSet (g, g.firstStep + d * kWindow + 2, 1.0f);
    hostSet (g, g.firstStep + d * kWindow + 3, 1.0f);
    hostSet (g, g.firstStep + d * kWindow + 8, 1.0f);
    show (g, d, "marked 3,4,9");
    hostSet (g, g.firstTie + d, 0.0f); show (g, d, "tie off");
    hostSet (g, g.firstRnd + d, 1.0f); hostSet (g, g.firstRnd + d, 0.0f); show (g, d, "random");
    int on = 0; for (int k = 0; k < 16; ++k) on += g.getBool (g.firstStep + d * kWindow + k);
    int notes = 0; for (int k = 0; k < 16; ++k) notes += g.uiPattern.lanes[d][k] != '-';
    printf ("buttons lit %d == steps used %d\n", on, notes);
    hostSet (g, g.stepPageParam, 1.0f); on = 0; for (int k = 0; k < 16; ++k) on += g.getBool (g.firstStep + d * kWindow + k);
    printf ("page 17-32 lit %d\n", on);
    g2::Pattern p; const bool okr = g.patternBox.read (p); printf ("audio copy ok %d, matches %d\n", okr, std::memcmp (p.lanes, g.uiPattern.lanes, sizeof p.lanes) == 0);
}
