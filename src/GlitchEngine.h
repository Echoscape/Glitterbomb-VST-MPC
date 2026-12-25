// GlitchEngine.h - Glitter Bomb's DSP: a lane sequencer driving ten glitch effects.
//
// Each effect (Modulator, Tape Stop, Retrigger, Reverser, Stretcher, Lofi, Distortion, Gater,
// Delay, Shuffler) runs only while its lane holds a note - or while the Randomizer lane holds
// a note and picked it, or while it's held from the touch screen. Every effect has its own
// filter (Off/LP/HP/BP/BS), mix, pan and volume, and the effects run in the preset's order.
//
// Allocation happens only in prepare(). process() is realtime-safe: no locks, no I/O, and
// transcendental functions only at control rate (every 16-32 samples).
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>
#include "Effects.h"
#include "EchoDSP.h"
#include "G2Preset.h"
#include "Layout.h"

namespace gb
{
using namespace sp::dsp;
using g2::kDevices;
using g2::kSlots;

struct Settings
{
    float v[kDevices][kSlots] {};      // normalised Glitch 2 values
    bool mute[kDevices] {};
    int trigger = 0;                   // 0 = none, 1..11 = hold device (trigger - 1) from the screen
    float masterMix = 1.0f, masterPan = 0.5f, masterVolume = 0.5f;
    bool softClip = false;
};

// Interpolating stereo history, indexed by absolute sample number.
struct Ring
{
    std::vector<float> l, r;
    int64_t mask = 0, w = 0;

    void prepare (int minSize)
    {
        int64_t n = 1;
        while (n < minSize) n <<= 1;
        l.assign ((size_t) n, 0.0f);
        r.assign ((size_t) n, 0.0f);
        mask = n - 1;
        w = 0;
    }
    void clear() { std::fill (l.begin(), l.end(), 0.0f); std::fill (r.begin(), r.end(), 0.0f); }
    void push (float a, float b) { l[(size_t) (w & mask)] = a; r[(size_t) (w & mask)] = b; ++w; }
    double clampPos (double p) const { return std::clamp (p, (double) (w - mask + 2), (double) (w - 1)); }
    void read (double p, float& a, float& b) const
    {
        p = clampPos (p);
        const double fl = std::floor (p);
        const int64_t i = (int64_t) fl;
        const float t = (float) (p - fl);
        const size_t i0 = (size_t) (i & mask), i1 = (size_t) ((i + 1) & mask);
        const float t1 = (i + 1 <= w - 1) ? t : 0.0f;
        a = l[i0] + (l[i1] - l[i0]) * t1;
        b = r[i0] + (r[i1] - r[i0]) * t1;
    }
    void readInt (int64_t p, float& a, float& b) const
    {
        p = std::clamp (p, w - mask + 2, w - 1);
        a = l[(size_t) (p & mask)];
        b = r[(size_t) (p & mask)];
    }
};

struct Ctx
{
    double sr = 44100.0, bpm = 120.0;
    double spbeat() const { return sr * 60.0 / bpm; }
    double secs (double s) const { return s * sr; }
};

struct Event
{
    double t0 = 0;        // samples since the note started (at this block)
    double len = 1;       // note length in samples
    uint32_t id = 0, seed = 1;
};

// ------------------------------------------------------------------ effect base

struct Effect
{
    virtual ~Effect() = default;
    const float* p = nullptr;          // this device's normalised values
    int device = 0;
    float t = 0;                       // samples since the note started
    float len = 1;

    virtual void prepare (const Ctx&) {}
    virtual void reset() {}
    virtual void configure (const Ctx&) {}          // control rate
    virtual void begin (const Event& e, const Ctx&) { t = (float) e.t0; len = (float) std::max (1.0, e.len); }
    // in place. Called every sample, active or not, so history stays current.
    virtual void tick (float& l, float& r, bool active) = 0;

    // tempo time of one of this effect's Fmt::Time slots, in samples
    float timeSamples (int slot, int timingSlot, const Ctx& c, float minS = 16.0f) const
    {
        float eMin = -2, eMax = 2;
        for (auto& s : deviceSlots (device)) if (s.slot == slot) { eMin = s.a; eMax = s.b; }
        return std::max (minS, (float) c.secs (timeSeconds (p[slot], choiceOf (p[timingSlot], 4), c.bpm, eMin, eMax)));
    }
    static float edge (float pos, float L, float fade = 48.0f)
    {
        return std::clamp (std::min (pos, L - pos) / fade, 0.0f, 1.0f);
    }
};

// Attack / release envelope over a note (used by the FM / modulation sends)
inline float arEnv (float t, float att, float rel)
{
    if (t < att) return t / att;
    return std::max (0.0f, 1.0f - (t - att) / rel);
}

// ------------------------------------------------------------------ Modulator

struct Modulator : Effect
{
    double phase = 0, inc = 0, base = 0;
    float depth = 0, osc = 0, spread = 0, fm = 0, att = 1, rel = 1, sr = 44100;
    int count = 0;
    void prepare (const Ctx& c) override { sr = (float) c.sr; }
    void reset() override { phase = 0; }
    void configure (const Ctx& c) override
    {
        base = logMap (p[7], 0.5f, 5000.0f) / c.sr;
        depth = p[8]; osc = p[9]; fm = (p[10] - 0.5f) * 2.0f; spread = p[13];
        att = std::max (1.0f, logMap (p[11], 1.0f, 4000.0f) * 0.001f * sr);
        rel = std::max (1.0f, logMap (p[12], 1.0f, 4000.0f) * 0.001f * sr);
    }
    void begin (const Event& e, const Ctx& c) override { Effect::begin (e, c); count = 0; }
    void tick (float& l, float& r, bool active) override
    {
        if (! active) { inc = base; return; }
        if ((count++ & 15) == 0) inc = base * std::exp2 (fm * 4.0f * arEnv (t, att, rel));
        phase += inc;
        if (phase >= 1.0) phase -= std::floor (phase);
        const float sl = fastSin01 (phase), sr2 = fastSin01 (phase + spread * 0.5);
        l = l * ((1.0f - depth) + depth * sl) + osc * sl * 0.5f;
        r = r * ((1.0f - depth) + depth * sr2) + osc * sr2 * 0.5f;
        t += 1.0f;
    }
};

// ------------------------------------------------------------------ Tape Stop

struct TapeStop : Effect
{
    Ring ring;
    double readPos = 0;
    float slow = 1, up = 1;
    int mode = 0;
    bool running = false;
    void prepare (const Ctx& c) override { ring.prepare ((int) (c.sr * 6)); }
    void reset() override { ring.clear(); running = false; }
    void configure (const Ctx& c) override
    {
        slow = timeSamples (7, 9, c, 64.0f);
        up = timeSamples (8, 9, c, 64.0f);
        mode = choiceOf (p[10], 4);
    }
    void begin (const Event& e, const Ctx& c) override
    {
        Effect::begin (e, c);
        readPos = (double) ring.w - t;
        running = true;
    }
    float rate() const
    {
        float S = slow, U = up;
        if (S + U > len) { const float k = len / (S + U); S *= k; U *= k; }
        switch (mode)
        {
            case 1:  return std::max (0.0f, 1.0f - t / S);
            case 2:  return t < U ? t / U : (t > len - S ? std::max (0.0f, (len - t) / S) : 1.0f);
            case 3:  return std::min (1.0f, t / U);
            default: return t < S ? 1.0f - t / S : (t > len - U ? std::min (1.0f, (t - (len - U)) / U) : 0.0f);
        }
    }
    void tick (float& l, float& r, bool active) override
    {
        ring.push (l, r);
        if (! active || ! running) return;
        const float k = rate();
        float a, b;
        ring.read (readPos, a, b);
        readPos = std::min (readPos + k * k, (double) ring.w);   // squared: tape-like slope
        l = a; r = b;
        t += 1.0f;
    }
};

// ------------------------------------------------------------------ Retrigger

struct Retrigger : Effect
{
    Ring ring;
    int64_t start = 0;
    float ph = 0, L = 1, Linit = 1, Lfinal = 1, trans = 0, gain = 1, decay = 0;
    int repeat = 0;
    void prepare (const Ctx& c) override { ring.prepare ((int) (c.sr * 6)); }
    void reset() override { ring.clear(); }
    void configure (const Ctx& c) override
    {
        Linit = timeSamples (8, 7, c, 32.0f);
        Lfinal = timeSamples (9, 7, c, 32.0f);
        trans = p[10];
        decay = p[11];
    }
    float sliceLength() const
    {
        const float prog = std::clamp (t / std::max (1.0f, trans * len), 0.0f, 1.0f);
        return Linit * std::pow (Lfinal / Linit, prog);
    }
    void begin (const Event& e, const Ctx& c) override
    {
        Effect::begin (e, c);
        start = ring.w - (int64_t) t;
        repeat = 0; gain = 1; L = sliceLength();
        ph = std::fmod (t, L);
        repeat = (int) (t / L);
    }
    void tick (float& l, float& r, bool active) override
    {
        ring.push (l, r);
        if (! active) return;
        if (ph >= L)
        {
            ph = 0; ++repeat;
            L = sliceLength();
            gain *= 1.0f - decay * 0.5f;
        }
        float a, b;
        ring.readInt (start + (int64_t) ph, a, b);
        const float g = gain * (repeat == 0 ? 1.0f : edge (ph, L));
        l = a * g;
        r = b * g;
        ph += 1.0f; t += 1.0f;
    }
};

// ------------------------------------------------------------------ Reverser

struct Reverser : Effect
{
    Ring ring;
    int64_t start = 0;
    float T = 1, A = 0, B = 1;
    void prepare (const Ctx& c) override { ring.prepare ((int) (c.sr * 6)); }
    void reset() override { ring.clear(); }
    void configure (const Ctx& c) override
    {
        T = timeSamples (7, 8, c, 256.0f);
        A = std::min (p[9], p[10]); B = std::max (p[9], p[10]);
        if (B - A < 0.02f) B = std::min (1.0f, A + 0.02f);
    }
    void begin (const Event& e, const Ctx& c) override { Effect::begin (e, c); start = ring.w - (int64_t) t; }
    void tick (float& l, float& r, bool active) override
    {
        ring.push (l, r);
        if (! active) return;
        const float seg = std::floor (t / T);
        const float pos = t - seg * T;
        const float a0 = A * T, b0 = B * T;
        if (pos >= a0 && pos < b0)
        {
            float a, b;
            ring.readInt (start + (int64_t) (seg * T) - 1 - (int64_t) pos, a, b);
            const float w = edge (pos - a0, b0 - a0, 64.0f);
            l += (a - l) * w;
            r += (b - r) * w;
        }
        t += 1.0f;
    }
};

// ------------------------------------------------------------------ Stretcher (granular slow-down)

struct Stretcher : Effect
{
    Ring ring;
    int64_t start = 0;
    double head = 0;
    float G = 2048, speed = 0.5f, cur = 0.5f, smooth = 0.5f, fm = 0, att = 1, rel = 1, jitter = 0, sr = 44100;
    float ph[2] = { 0, 0 };
    double gs[2] = { 0, 0 };
    uint32_t seed = 1, grainCount = 0;
    int count = 0;
    void prepare (const Ctx& c) override { ring.prepare ((int) (c.sr * 6)); sr = (float) c.sr; }
    void reset() override { ring.clear(); }
    void configure (const Ctx& c) override
    {
        speed = speedOf (p[7]);
        G = std::max (64.0f, logMap (p[8], 5.0f, 500.0f) * 0.001f * (float) c.sr);
        smooth = p[9]; fm = (p[10] - 0.5f) * 2.0f; jitter = p[13];
        att = std::max (1.0f, logMap (p[11], 1.0f, 4000.0f) * 0.001f * sr);
        rel = std::max (1.0f, logMap (p[12], 1.0f, 4000.0f) * 0.001f * sr);
    }
    void begin (const Event& e, const Ctx& c) override
    {
        Effect::begin (e, c);
        start = ring.w - (int64_t) t;
        head = (double) start + t * speed;
        ph[0] = 0; ph[1] = G * 0.5f;
        gs[0] = gs[1] = head - G;
        seed = e.seed ^ (e.id * 2654435761u); grainCount = 0; count = 0; cur = speed;
    }
    void tick (float& l, float& r, bool active) override
    {
        ring.push (l, r);
        if (! active) return;
        if ((count++ & 15) == 0) cur = speed * std::exp2 (fm * 2.0f * arEnv (t, att, rel));
        head += cur;
        const double recorded = (double) (ring.w - 1 - start);
        if (head > (double) (ring.w - 1)) head = (double) start + std::fmod (head - (double) start, std::max (1.0, recorded));
        float ol = 0, orr = 0;
        for (int g = 0; g < 2; ++g)
        {
            if (ph[g] >= G)
            {
                ph[g] -= G;
                const float j = echo::hash01 ((int64_t) seed + grainCount++) * jitter * G;
                gs[g] = head - G - j;
            }
            const float x = ph[g] / G;
            const float tri = 1.0f - std::fabs (2.0f * x - 1.0f);
            const float s = fastSin01 (x * 0.5);
            const float w = tri + (s * s - tri) * smooth;
            float a, b;
            ring.read (gs[g] + ph[g], a, b);
            ol += a * w; orr += b * w;
            ph[g] += 1.0f;
        }
        l = ol; r = orr;
        t += 1.0f;
    }
};

// ------------------------------------------------------------------ Lofi

struct Lofi : Effect
{
    float rate = 44100, q = 128, fm = 0, att = 1, rel = 1, sr = 44100, inc = 1;
    bool unsignedMode = false;
    double phase = 1.0;
    float hl = 0, hr = 0;
    int count = 0;
    void prepare (const Ctx& c) override { sr = (float) c.sr; }
    void configure (const Ctx&) override
    {
        rate = logMap (p[7], 100.0f, 44100.0f);
        q = std::exp2 (bitsOf (p[8]) - 1.0f);
        unsignedMode = choiceOf (p[9], 2) == 1;
        fm = (p[10] - 0.5f) * 2.0f;
        att = std::max (1.0f, logMap (p[11], 1.0f, 4000.0f) * 0.001f * sr);
        rel = std::max (1.0f, logMap (p[12], 1.0f, 4000.0f) * 0.001f * sr);
    }
    void begin (const Event& e, const Ctx& c) override { Effect::begin (e, c); count = 0; phase = 1.0; }
    float crush (float x) const
    {
        if (! unsignedMode) return std::round (x * q) / q;
        const float u = std::clamp (x * 0.5f + 0.5f, 0.0f, 1.0f);
        return std::floor (u * q * 2.0f) / (q * 2.0f) * 2.0f - 1.0f;
    }
    void tick (float& l, float& r, bool active) override
    {
        if (! active) return;
        if ((count++ & 15) == 0) inc = std::min (1.0f, rate * std::exp2 (fm * 3.0f * arEnv (t, att, rel)) / sr);
        phase += inc;
        if (phase >= 1.0) { phase -= std::floor (phase); hl = crush (l); hr = crush (r); }
        l = hl; r = hr;
        t += 1.0f;
    }
};

// ------------------------------------------------------------------ Distortion

struct Distortion : Effect
{
    int mode = 0;
    float morph = 0;
    float g = 1, tone = 0, wet = 1, dry = 0, lpA = 0.15f, lpl = 0, lpr = 0, dcx[2] = {}, dcy[2] = {};
    void prepare (const Ctx& c) override { lpA = (float) (1.0 - std::exp (-kPi * 2.0 * 1200.0 / c.sr)); }
    void reset() override { lpl = lpr = 0; dcx[0] = dcx[1] = dcy[0] = dcy[1] = 0; }
    void configure (const Ctx&) override
    {
        const float x = std::clamp (p[7], 0.0f, 1.0f) * 3.0f;      // Razor > Shape > Fold > Shift morph
        mode = std::min (2, (int) x);
        morph = x - (float) mode;
        g = std::pow (10.0f, driveDbOf (p[8]) / 20.0f);
        tone = (p[9] - 0.5f) * 2.0f; wet = p[10]; dry = p[11];
    }
    float shape (float x) const
    {
        x *= g;
        const float a = shapeOf (mode, x);
        return morph > 0.001f ? a + (shapeOf (mode + 1, x) - a) * morph : a;
    }
    static float shapeOf (int m, float x)
    {
        switch (m)
        {
            case 0:  return std::clamp (x, -1.0f, 1.0f);
            case 2:  { const float u = (x + 1.0f) * 0.25f; const float f = u - std::floor (u); return 1.0f - std::fabs (4.0f * f - 2.0f); }
            case 3:  return fastTanh (x + 0.6f) - 0.5370f;
            default: return fastTanh (x);
        }
    }
    float channel (float x, float& lp, int ch)
    {
        float y = shape (x);
        { const float o = y - dcx[ch] + 0.995f * dcy[ch]; dcx[ch] = y; dcy[ch] = o; y = o; }
        lp += lpA * (y - lp);
        y = tone < 0 ? y + (lp - y) * -tone : y + (y - lp) * tone;
        return y * wet * 0.8f + x * dry;
    }
    void tick (float& l, float& r, bool active) override
    {
        if (! active) return;
        l = channel (l, lpl, 0);
        r = channel (r, lpr, 1);
    }
};

// ------------------------------------------------------------------ Gater

struct Gater : Effect
{
    const float* steps = nullptr;      // 16 volumes (from the pattern)
    float Ts = 1000, c = 0.01f, g = 1, sr = 44100;
    void prepare (const Ctx& cx) override { sr = (float) cx.sr; }
    void configure (const Ctx& cx) override
    {
        Ts = timeSamples (8, 9, cx, 32.0f);
        const float tau = 0.0005f * sr + p[7] * Ts * 0.5f;
        c = 1.0f - std::exp (-1.0f / std::max (1.0f, tau));
    }
    void tick (float& l, float& r, bool active) override
    {
        if (! active) return;
        const int k = ((int) (t / Ts)) & 15;
        g += c * ((steps ? steps[k] : 1.0f) - g);
        l *= g; r *= g;
        t += 1.0f;
    }
};

// ------------------------------------------------------------------ Delay (keeps its tail)

struct Delay : Effect
{
    DelayLine dl, dr;
    float target = 1, curL = 1, curR = 1, slewC = 0.01f, spread = 0, send = 0.5f, fb = 0.5f, ret = 0.5f, sr = 44100, sendEnv = 0;
    void prepare (const Ctx& c) override { dl.prepare ((int) (c.sr * 6)); dr.prepare ((int) (c.sr * 6)); sr = (float) c.sr; }
    void reset() override { dl.clear(); dr.clear(); sendEnv = 0; }
    void configure (const Ctx& c) override
    {
        target = std::min (timeSamples (8, 7, c, 32.0f), sr * 5.0f);
        slewC = 1.0f - std::exp (-1.0f / (sr * (0.001f + p[9] * 0.5f)));
        spread = (p[10] - 0.5f) * 2.0f;
        send = p[11]; fb = p[12] * 0.95f; ret = p[13];
    }
    // returns only the delayed signal; the dry signal is handled by the caller
    void tick (float& l, float& r, bool active) override
    {
        sendEnv += ((active ? 1.0f : 0.0f) - sendEnv) * 0.005f;
        const float tR = std::max (32.0f, target * (1.0f + 0.5f * spread));
        curL += slewC * (target - curL);
        curR += slewC * (tR - curR);
        const float yl = dl.read (curL), yr = dr.read (curR);
        dl.push (l * send * sendEnv + yl * fb);
        dr.push (r * send * sendEnv + yr * fb);
        l = yl * ret; r = yr * ret;
    }
};

// ------------------------------------------------------------------ Shuffler

struct Shuffler : Effect
{
    Ring ring;
    float lo = 1000, hi = 1000, range = 0, shuffle = 0, repeatP = 0, reverseP = 0, ph = 0, L = 1;
    int timing = 1;
    double spbeat = 22050;
    int64_t sliceStart = 0, source = 0, prevSource = 0;
    float prevL = 0;
    bool rev = false, live = true;
    uint32_t seed = 1, id = 0, slice = 0;
    void prepare (const Ctx& c) override { ring.prepare ((int) (c.sr * 6)); }
    void reset() override { ring.clear(); }
    void configure (const Ctx& c) override
    {
        const float a = timeSamples (8, 7, c, 128.0f), b = timeSamples (9, 7, c, 128.0f);
        lo = std::min (a, b); hi = std::max (a, b);
        range = p[10]; shuffle = p[11]; repeatP = p[12]; reverseP = p[13];
        timing = choiceOf (p[7], 4);
        spbeat = c.spbeat();
    }
    float rnd (int k) const { return echo::hash01 ((int64_t) seed * 7919 + (int64_t) id * 104729 + (int64_t) slice * 31 + k); }
    void choose()
    {
        sliceStart = ring.w;
        float len = lo * std::pow (hi / lo, rnd (0));
        if (timing != 0)                                   // snap to the grid of the shortest value
            len = lo * std::exp2 (std::round (std::log2 (len / lo)));
        if (slice > 0 && rnd (1) < repeatP && prevL > 0) { source = prevSource; L = prevL; live = false; rev = false; }
        else
        {
            L = len;
            rev = rnd (2) < reverseP;
            const float maxBack = std::max ((float) (range * 4.0 * spbeat), L);
            if (rev || rnd (3) < shuffle)
            {
                const int steps = std::max (1, (int) (maxBack / L));
                source = sliceStart - (int64_t) (L * (1 + (int) (rnd (4) * steps)));
                live = false;
            }
            else { source = sliceStart; live = true; }
        }
        prevSource = source; prevL = L;
        ++slice; ph = 0;
    }
    void begin (const Event& e, const Ctx& c) override
    {
        Effect::begin (e, c);
        seed = e.seed; id = e.id; slice = 0; prevL = 0;
        choose();
    }
    void tick (float& l, float& r, bool active) override
    {
        ring.push (l, r);
        if (! active) return;
        if (ph >= L) choose();
        if (! live)
        {
            float a, b;
            ring.readInt (rev ? source + (int64_t) (L - 1 - ph) : source + (int64_t) ph, a, b);
            const float w = edge (ph, L);
            l += (a - l) * w;
            r += (b - r) * w;
        }
        ph += 1.0f; t += 1.0f;
    }
};

// ------------------------------------------------------------------ per-effect channel strip

struct Strip
{
    double l1 = 0, l2 = 0, r1 = 0, r2 = 0;
    Svf fl, fr;
    int type = 0;
    float mix = 1, gl = 1, gr = 1;
    void reset() { fl.reset(); fr.reset(); }
    void configure (const float* p, double sr)
    {
        type = choiceOf (p[4], 5);
        mix = p[1];
        const float pan = p[2], vol = p[3] * 2.0f;
        gl = vol * std::min (1.0f, 2.0f * (1.0f - pan));
        gr = vol * std::min (1.0f, 2.0f * pan);
        if (type != 0)
        {
            const double fc = logMap (p[5], 20.0f, 20000.0f), q = qOf (p[6]);
            fl.set (fc, q, sr); fr.set (fc, q, sr);
        }
    }
    static float pick (int type, double x, double lp, double bp, double hp)
    {
        switch (type)
        {
            case 1: return (float) lp;
            case 2: return (float) hp;
            case 3: return (float) bp;
            default: return (float) (x - bp);      // band stop (notch-ish)
        }
    }
    void filter (float& l, float& r)
    {
        if (type == 0) return;
        double lp, bp, hp;
        fl.tick (l, lp, bp, hp); l = pick (type, l, lp, bp, hp);
        fr.tick (r, lp, bp, hp); r = pick (type, r, lp, bp, hp);
    }
};

// ------------------------------------------------------------------ the engine

class Engine
{
public:
    Engine()
    {
        fx[g2::kModulator] = std::make_unique<Modulator>();
        fx[g2::kTapeStop] = std::make_unique<TapeStop>();
        fx[g2::kRetrigger] = std::make_unique<Retrigger>();
        fx[g2::kReverser] = std::make_unique<Reverser>();
        fx[g2::kStretcher] = std::make_unique<Stretcher>();
        fx[g2::kLofi] = std::make_unique<Lofi>();
        fx[g2::kDistortion] = std::make_unique<Distortion>();
        fx[g2::kGater] = std::make_unique<Gater>();
        fx[g2::kDelay] = std::make_unique<Delay>();
        fx[g2::kShuffler] = std::make_unique<Shuffler>();
        for (int d = 1; d < kDevices; ++d) { fx[d]->p = s.v[d]; fx[d]->device = d; }
    }

    void prepare (double sampleRate)
    {
        ctx.sr = sampleRate;
        for (int d = 1; d < kDevices; ++d) { fx[d]->p = s.v[d]; fx[d]->prepare (ctx); }
        reset();
    }

    void reset()
    {
        for (int d = 1; d < kDevices; ++d) { fx[d]->reset(); strip[d].reset(); act[d] = 0; evId[d] = 0; on[d] = false; }
        randId = 0; randPick = 0; lastTrigger = 0; manualPick = 0; clock = 0;
    }

    // live state for the screen
    int currentStep = -1;
    uint32_t activeMask = 0;           // bit d = device d is sounding

    void process (const float* inL, const float* inR, float* outL, float* outR, int n,
                  double ppq, bool playing, double bpm, const Settings& settings, const g2::Pattern& pattern)
    {
        s = settings;                  // copy: effects point into s.v
        ctx.bpm = std::clamp (bpm, 20.0, 400.0);
        static_cast<Gater*> (fx[g2::kGater].get())->steps = pattern.gater;
        const double bps = ctx.bpm / 60.0 / ctx.sr;

        for (int startI = 0; startI < n; startI += kBlock)
        {
            const int end = std::min (n, startI + kBlock);
            sequence (ppq + startI * bps, playing, pattern);
            for (int d = 1; d < kDevices; ++d) { fx[d]->configure (ctx); strip[d].configure (s.v[d], ctx.sr); }

            for (int i = startI; i < end; ++i)
            {
                const float xl = inL[i], xr = inR[i];
                float l = xl, r = xr;
                for (int k = 0; k < kDevices; ++k)
                {
                    const int d = pattern.order[k];
                    if (d <= 0 || d >= kDevices) continue;
                    run (d, l, r);
                }
                const float m = s.masterMix;
                float ol = xl + (l - xl) * m, orr = xr + (r - xr) * m;
                const float vol = s.masterVolume * 2.0f;
                ol *= vol * std::min (1.0f, 2.0f * (1.0f - s.masterPan));
                orr *= vol * std::min (1.0f, 2.0f * s.masterPan);
                if (s.softClip) { ol = fastTanh (ol); orr = fastTanh (orr); }
                outL[i] = std::isfinite (ol) ? ol : 0.0f;
                outR[i] = std::isfinite (orr) ? orr : 0.0f;
                ++clock;
            }
        }
    }

private:
    static constexpr int kBlock = 32;

    void run (int d, float& l, float& r)
    {
        Effect& e = *fx[d];
        Strip& st = strip[d];
        const float target = on[d] ? 1.0f : 0.0f;
        act[d] += (target - act[d]) * 0.02f;               // ~1.5 ms crossfade
        if (act[d] < 1e-4f) act[d] = 0.0f;

        if (d == g2::kDelay)
        {
            float yl = l, yr = r;
            e.tick (yl, yr, on[d]);
            st.filter (yl, yr);
            l += yl * st.mix * st.gl;
            r += yr * st.mix * st.gr;
            return;
        }
        float yl = l, yr = r;
        e.tick (yl, yr, on[d] || act[d] > 0.0f);
        if (act[d] <= 0.0f) return;
        st.filter (yl, yr);
        yl = l + (yl - l) * st.mix;
        yr = r + (yr - r) * st.mix;
        yl *= st.gl; yr *= st.gr;
        l += (yl - l) * act[d];
        r += (yr - r) * act[d];
    }

    // Where is each lane? Sets on[] and starts effects on new notes.
    void sequence (double ppq, bool playing, const g2::Pattern& pt)
    {
        const double spb = ctx.spbeat();
        bool want[kDevices] = {};
        Event ev[kDevices];
        uint32_t ids[kDevices] = {};
        currentStep = -1;

        if (playing)
        {
            const int beats = std::clamp (pt.beats, 1, 8), per = std::clamp (pt.stepsPerBeat, 1, 8);
            const int N = beats * per;
            const double loop = std::floor (ppq / beats);
            const double pos = ppq - loop * beats;               // 0 .. beats
            const int step = std::clamp ((int) (pos * per), 0, N - 1);
            currentStep = step;
            for (int d = 0; d < kDevices; ++d)
            {
                const char* lane = pt.lanes[d];
                if (lane[step] == '-' || s.mute[d]) continue;
                int st0 = step;
                while (st0 > 0 && lane[st0] == '+') --st0;
                int en = st0 + 1;
                while (en < N && lane[en] == '+') ++en;
                want[d] = true;
                ids[d] = (uint32_t) ((int64_t) loop * 64 + st0) + 1;
                ev[d].t0 = (pos - (double) st0 / per) * spb;
                ev[d].len = (double) (en - st0) / per * spb;
                ev[d].id = ids[d];
                ev[d].seed = pt.seed;
            }
        }

        // Randomizer lane: each note picks one effect, weighted by the effects' Weight values
        if (want[0])
        {
            if (ids[0] != randId)
            {
                randId = ids[0];
                randPick = pickWeighted (echo::hash01 ((int64_t) pt.seed * 131 + ids[0]));
                randEvent = ev[0];
            }
            if (randPick > 0 && ! want[randPick])
            {
                want[randPick] = true;
                ids[randPick] = ids[0] ^ 0x80000000u;
                ev[randPick] = ev[0];
                ev[randPick].id = ids[randPick];
            }
        }
        else randId = 0;

        // Held from the screen (works with the transport stopped too)
        const int trig = std::clamp (s.trigger, 0, kDevices);
        if (trig != lastTrigger)
        {
            lastTrigger = trig;
            manualStart = clock;
            manualPick = trig == 1 ? pickWeighted (echo::hash01 (clock)) : trig - 1;
        }
        if (trig > 0 && manualPick > 0 && ! s.mute[manualPick])
        {
            const int d = manualPick;
            want[d] = true;
            ids[d] = 0x40000000u + (uint32_t) (manualStart & 0x3FFFFFFF);
            ev[d].t0 = (double) (clock - manualStart);
            ev[d].len = 4.0 * spb;
            ev[d].id = ids[d];
            ev[d].seed = pt.seed;
        }

        activeMask = want[0] ? 1u : 0u;
        for (int d = 1; d < kDevices; ++d)
        {
            if (want[d] && (! on[d] || ids[d] != evId[d])) fx[d]->begin (ev[d], ctx);
            on[d] = want[d];
            evId[d] = want[d] ? ids[d] : 0;
            if (want[d]) activeMask |= 1u << d;
        }
    }

    int pickWeighted (float r) const
    {
        float sum = 0;
        for (int d = 1; d < kDevices; ++d) if (! s.mute[d]) sum += s.v[d][0];
        if (sum <= 1e-6f) return 0;
        float x = r * sum;
        for (int d = 1; d < kDevices; ++d)
        {
            if (s.mute[d]) continue;
            x -= s.v[d][0];
            if (x <= 0) return d;
        }
        return kDevices - 1;
    }

    Ctx ctx;
    Settings s;
    std::unique_ptr<Effect> fx[kDevices];
    Strip strip[kDevices];
    float act[kDevices] {};
    bool on[kDevices] {};
    uint32_t evId[kDevices] {};
    uint32_t randId = 0;
    int randPick = 0, lastTrigger = 0, manualPick = 0;
    Event randEvent;
    int64_t clock = 0, manualStart = 0;
};
} // namespace gb
