// Layout.h - which Glitch 2 values Glitter Bomb exposes, and how normalised values map to sound.
//
// Every effect parameter is stored exactly as Glitch 2 stores it (a 0..1 value), so a preset
// lands on the MPC knobs 1:1. The functions here turn those values into Hz / ms / beats.
//
// The per-effect slot order was worked out from Glitch 2's user guide and from the shape of
// the values in real preset files (which slots are on a 4- or 5-step grid, their defaults).
// Slots marked "unknown" in the notes below are read but not used.
#pragma once

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "G2Preset.h"

namespace gb
{
enum class Fmt { Pct, Bi, Vol, Choice, Morph, Hz, Ms, Time, Q, Speed, Bits, Db };

struct Slot
{
    int slot;
    const char* id;          // stable id suffix
    const char* name;        // shown on the MPC (prefixed with the effect's short name)
    Fmt fmt;
    float a = 0, b = 0;      // range for Hz / Ms
    std::vector<std::string> choices {};
    int timingSlot = -1;     // for Fmt::Time: the slot holding Free/Even/Triplet/Dotted
};

inline const std::vector<std::string>& timingNames() { static const std::vector<std::string> n { "Free", "Even", "Triplet", "Dotted" }; return n; }
inline const std::vector<std::string>& filterNames() { static const std::vector<std::string> n { "Off", "Low Pass", "High Pass", "Band Pass", "Band Stop" }; return n; }

inline const char* shortName (int d)
{
    static const char* n[g2::kDevices] = { "Rnd", "Mod", "Tape", "Retr", "Rev", "Str", "Lofi", "Dist", "Gate", "Dly", "Shuf" };
    return (d >= 0 && d < g2::kDevices) ? n[d] : "?";
}

// Slots shared by every effect (the Randomizer only uses slot 0 of the others, as its weights).
inline const std::vector<Slot>& commonSlots()
{
    static const std::vector<Slot> s {
        { 1, "mix", "Mix", Fmt::Pct },
        { 2, "pan", "Pan", Fmt::Bi },
        { 3, "vol", "Vol", Fmt::Vol },
        { 4, "filter", "Filter", Fmt::Choice, 0, 0, filterNames() },
        { 5, "cutoff", "Cutoff", Fmt::Hz, 20.0f, 20000.0f },
        { 6, "reso", "Reso", Fmt::Q },
    };
    return s;
}

inline const std::vector<Slot>& deviceSlots (int d)
{
    static const std::vector<Slot> none;
    static const std::vector<Slot> mod {
        { 7, "freq", "Freq", Fmt::Hz, 0.5f, 5000.0f }, { 8, "depth", "Depth", Fmt::Pct }, { 9, "osc", "Osc", Fmt::Pct },
        { 10, "fm", "FM", Fmt::Bi }, { 11, "att", "Attack", Fmt::Ms, 1.0f, 4000.0f }, { 12, "rel", "Release", Fmt::Ms, 1.0f, 4000.0f },
        { 13, "spread", "Spread", Fmt::Pct } };
    static const std::vector<Slot> tape {
        { 7, "slow", "Slow", Fmt::Time, -4, 2, {}, 9 }, { 8, "speedup", "Speed Up", Fmt::Time, -4, 2, {}, 9 },
        { 9, "timing", "Timing", Fmt::Choice, 0, 0, timingNames() },
        { 10, "mode", "Mode", Fmt::Choice, 0, 0, { "Stop/Start", "Stop", "Start/Stop", "Start" } } };
    static const std::vector<Slot> retr {
        { 7, "timing", "Timing", Fmt::Choice, 0, 0, timingNames() },
        { 8, "init", "Start Spd", Fmt::Time, -6, 0, {}, 7 }, { 9, "final", "End Spd", Fmt::Time, -6, 0, {}, 7 },
        { 10, "trans", "Transit", Fmt::Pct }, { 11, "decay", "Decay", Fmt::Pct } };
    static const std::vector<Slot> rev {
        { 7, "time", "Time", Fmt::Time, -3, 2, {}, 8 }, { 8, "timing", "Timing", Fmt::Choice, 0, 0, timingNames() },
        { 9, "pa", "Point A", Fmt::Pct }, { 10, "pb", "Point B", Fmt::Pct } };
    static const std::vector<Slot> str {
        { 7, "speed", "Speed", Fmt::Speed }, { 8, "grain", "Grain", Fmt::Ms, 5.0f, 500.0f }, { 9, "smooth", "Smooth", Fmt::Pct },
        { 10, "fm", "Mod Amt", Fmt::Bi }, { 11, "att", "Attack", Fmt::Ms, 1.0f, 4000.0f }, { 12, "rel", "Release", Fmt::Ms, 1.0f, 4000.0f },
        { 13, "jitter", "Jitter", Fmt::Pct } };
    static const std::vector<Slot> lofi {
        { 7, "rate", "Rate", Fmt::Hz, 50.0f, 32000.0f }, { 8, "bits", "Bits", Fmt::Bits },
        { 9, "mode", "Mode", Fmt::Choice, 0, 0, { "Signed", "Unsigned" } },
        { 10, "fm", "FM", Fmt::Bi }, { 11, "att", "Attack", Fmt::Ms, 1.0f, 4000.0f }, { 12, "rel", "Release", Fmt::Ms, 1.0f, 4000.0f } };
    static const std::vector<Slot> dist {
        { 7, "mode", "Mode", Fmt::Morph, 0, 0, { "Razor", "Shape", "Fold", "Shift" } },
        { 8, "drive", "Drive", Fmt::Db }, { 9, "tone", "Tone", Fmt::Bi }, { 10, "wet", "Wet", Fmt::Pct }, { 11, "dry", "Dry", Fmt::Pct } };
    static const std::vector<Slot> gate {
        { 7, "smooth", "Smooth", Fmt::Pct }, { 8, "step", "Step", Fmt::Time, -4, 0, {}, 9 },
        { 9, "timing", "Timing", Fmt::Choice, 0, 0, timingNames() } };
    static const std::vector<Slot> dly {
        { 7, "time", "Time", Fmt::Time, -2, 2, {}, 8 }, { 8, "timing", "Timing", Fmt::Choice, 0, 0, timingNames() },
        { 9, "slew", "Slew", Fmt::Pct }, { 10, "spread", "Spread", Fmt::Bi }, { 11, "send", "Send", Fmt::Pct },
        { 12, "fb", "Fdbk", Fmt::Pct }, { 13, "ret", "Return", Fmt::Pct } };
    static const std::vector<Slot> shuf {
        { 7, "timing", "Timing", Fmt::Choice, 0, 0, timingNames() }, { 8, "min", "Min", Fmt::Time, -3, 1, {}, 7 },
        { 9, "max", "Max", Fmt::Time, -3, 1, {}, 7 }, { 10, "range", "Range", Fmt::Pct }, { 11, "shuffle", "Shuffle", Fmt::Pct },
        { 12, "repeat", "Repeat", Fmt::Pct }, { 13, "reverse", "Reverse", Fmt::Pct } };
    switch (d)
    {
        case g2::kModulator: return mod;   case g2::kTapeStop: return tape;  case g2::kRetrigger: return retr;
        case g2::kReverser: return rev;    case g2::kStretcher: return str;  case g2::kLofi: return lofi;
        case g2::kDistortion: return dist; case g2::kGater: return gate;     case g2::kDelay: return dly;
        case g2::kShuffler: return shuf;   default: return none;
    }
}

// ------------------------------------------------------------------ value mapping

inline float logMap (float n, float a, float b) { return a * std::pow (b / a, n); }
inline float qOf (float n) { return 0.5f * std::pow (2.0f, 4.0f * n); }               // 0.5 .. 8 (0.2 -> 0.87)
inline float speedOf (float n) { return std::pow (2.0f, (n - 0.5f) * 4.0f); }        // 0.25x .. 4x
inline float bitsOf (float n) { return 1.0f + 15.0f * n; }
inline float driveDbOf (float n) { return 48.0f * n; }
inline int choiceOf (float n, int count) { return std::clamp ((int) std::lround (n * (float) (count - 1)), 0, count - 1); }

// A tempo time. The value sweeps an exponent e (beats = 2^e) between the slot's range;
// Even / Triplet / Dotted snap e to a whole number (straight, x2/3, x1.5 note values), Free
// keeps it continuous and reads it as milliseconds at 120 BPM (so Free times ignore tempo).
inline double timeExp (float n, float eMin, float eMax) { return eMin + (eMax - eMin) * n; }

inline double timeSeconds (float n, int timing, double bpm, float eMin, float eMax)
{
    const double e = timeExp (n, eMin, eMax);
    if (timing == 0) return 0.5 * std::pow (2.0, e);
    const double f = timing == 2 ? 2.0 / 3.0 : timing == 3 ? 1.5 : 1.0;
    return std::pow (2.0, std::round (e)) * f * 60.0 / std::max (20.0, bpm);
}

inline std::string noteName (float n, int timing, float eMin, float eMax)
{
    const double e = timeExp (n, eMin, eMax);
    if (timing == 0)
    {
        char b[32];
        const double ms = 500.0 * std::pow (2.0, e);
        std::snprintf (b, sizeof (b), ms >= 1000 ? "%.2f s" : ms >= 100 ? "%.0f ms" : "%.1f ms", ms >= 1000 ? ms * 0.001 : ms);
        return b;
    }
    static const char* names[] = { "1/256", "1/128", "1/64", "1/32", "1/16", "1/8", "1/4", "1/2", "1 Bar", "2 Bars" };
    std::string s = names[std::clamp ((int) std::round (e) + 6, 0, 9)];
    if (timing == 2) s += "T";
    if (timing == 3) s += "D";
    return s;
}

inline std::string describe (const Slot& s, float n, const float* deviceValues)
{
    char b[48];
    switch (s.fmt)
    {
        case Fmt::Pct:    std::snprintf (b, sizeof (b), "%.0f%%", n * 100.0f); break;
        case Fmt::Bi:     std::snprintf (b, sizeof (b), "%+.0f%%", (n - 0.5f) * 200.0f); break;
        case Fmt::Vol:    std::snprintf (b, sizeof (b), "%.0f%%", n * 200.0f); break;
        case Fmt::Hz:     { const float hz = logMap (n, s.a, s.b); std::snprintf (b, sizeof (b), hz >= 1000 ? "%.1f kHz" : hz >= 10 ? "%.0f Hz" : "%.2f Hz", hz >= 1000 ? hz * 0.001f : hz); break; }
        case Fmt::Ms:     { const float ms = logMap (n, s.a, s.b); std::snprintf (b, sizeof (b), ms >= 1000 ? "%.2f s" : "%.0f ms", ms >= 1000 ? ms * 0.001f : ms); break; }
        case Fmt::Q:      std::snprintf (b, sizeof (b), "Q %.2f", qOf (n)); break;
        case Fmt::Speed:  std::snprintf (b, sizeof (b), "%.2fx", speedOf (n)); break;
        case Fmt::Bits:   std::snprintf (b, sizeof (b), "%.1f bit", bitsOf (n)); break;
        case Fmt::Db:     std::snprintf (b, sizeof (b), "%.1f dB", driveDbOf (n)); break;
        case Fmt::Time:   return noteName (n, s.timingSlot >= 0 && deviceValues ? choiceOf (deviceValues[s.timingSlot], 4) : 1, s.a, s.b);
        case Fmt::Morph:
        {
            const float x = n * (float) (s.choices.size() - 1);
            const int i = std::clamp ((int) x, 0, (int) s.choices.size() - 2);
            const float f = x - (float) i;
            if (f < 0.05f) return s.choices[(size_t) i];
            if (f > 0.95f) return s.choices[(size_t) i + 1];
            std::snprintf (b, sizeof (b), "%s>%s %.0f%%", s.choices[(size_t) i].c_str(), s.choices[(size_t) i + 1].c_str(), f * 100.0f);
            break;
        }
        case Fmt::Choice: return s.choices.empty() ? std::string() : s.choices[(size_t) choiceOf (n, (int) s.choices.size())];
    }
    return b;
}
} // namespace gb
