// G2Preset.h - reader for Glitch 2 program (.g2prg) and bank (.g2bnk) files.
//
// Both are small XML documents:
//   <GlitchProgram doc_version="3"> Name, QuantizeFactor, TriggerMode, MasterMix, MasterPanning,
//       MasterVolume, DeviceOrder, ActiveSceneIndex, SoftClip, Scene<N>... </GlitchProgram>
//   <GlitchDocument doc_version="1|3"> ActiveProgramIndex, Program<N> (same fields as above)... </GlitchDocument>
//   Scene<N>: ParameterValues (normalised floats: 10 for the Randomizer, then 20 per effect),
//             Sequencer (NumBeats, NumStepsPerBeat, LoopEnabled, Sequence<device> = 64 chars of
//             '-' empty, '*' note start, '+' note held), Seed, GaterVolumeSteps (16 floats).
//
// Load-time only (allocates). Never call from process().
#pragma once

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
#include <dirent.h>
#include <sys/stat.h>

namespace g2
{
constexpr int kDevices = 11;          // Randomizer + 10 effects
constexpr int kSlots = 20;            // values per effect in ParameterValues
constexpr int kMaxSteps = 64;

enum Device { kRandomizer = 0, kModulator, kTapeStop, kRetrigger, kReverser, kStretcher,
              kLofi, kDistortion, kGater, kDelay, kShuffler };

inline const char* deviceName (int d)
{
    static const char* n[kDevices] = { "Randomizer", "Modulator", "Tape Stop", "Retrigger", "Reverser",
                                       "Stretcher", "Lofi", "Distortion", "Gater", "Delay", "Shuffler" };
    return (d >= 0 && d < kDevices) ? n[d] : "?";
}

// Everything the sequencer needs, kept as a flat POD so it can be copied lock-free.
struct Pattern
{
    int beats = 4, stepsPerBeat = 4;
    bool loop = true;
    uint32_t seed = 1;
    char lanes[kDevices][kMaxSteps];
    float gater[16];
    int order[kDevices];               // processing order (device indices)

    Pattern() { clear(); }
    void clear()
    {
        std::memset (lanes, '-', sizeof (lanes));
        for (int i = 0; i < 16; ++i) gater[i] = (i % 2 == 0) ? 1.0f : 0.0f;
        for (int i = 0; i < kDevices; ++i) order[i] = i;
    }
    int numSteps() const { return std::clamp (beats, 1, 8) * std::clamp (stepsPerBeat, 1, 8); }
};

struct Scene
{
    int index = 0;                     // Scene<N> number (Glitch maps scenes to MIDI notes)
    float values[kDevices][kSlots];    // normalised, slot layout per device
    Pattern pattern;
    Scene() { std::memset (values, 0, sizeof (values)); }
};

struct Program
{
    std::string name;
    float masterMix = 1.0f, masterPan = 0.5f, masterVolume = 0.5f;
    bool softClip = false;
    int activeScene = 0;               // index into scenes (not the Scene<N> number)
    std::vector<Scene> scenes;
};

// ------------------------------------------------------------------ tiny XML tree with text

struct Node
{
    std::string tag, text;
    std::vector<std::unique_ptr<Node>> kids;
    const Node* child (const char* t) const
    {
        for (auto& k : kids) if (k->tag == t) return k.get();
        return nullptr;
    }
    std::string str (const char* t, const std::string& def = {}) const { auto* c = child (t); return c ? c->text : def; }
    double num (const char* t, double def) const
    {
        auto* c = child (t);
        if (c == nullptr || c->text.empty()) return def;
        char* end = nullptr;
        const double v = std::strtod (c->text.c_str(), &end);
        return end == c->text.c_str() ? def : v;
    }
    bool flag (const char* t, bool def) const
    {
        auto* c = child (t);
        if (c == nullptr) return def;
        return c->text == "true" || c->text == "1";
    }
};

namespace detail
{
inline void decode (std::string& s)
{
    if (s.find ('&') == std::string::npos) return;
    std::string o;
    for (size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] != '&') { o += s[i]; continue; }
        const size_t semi = s.find (';', i);
        if (semi == std::string::npos || semi - i > 8) { o += s[i]; continue; }
        const std::string e = s.substr (i + 1, semi - i - 1);
        if (e == "amp") o += '&'; else if (e == "lt") o += '<'; else if (e == "gt") o += '>';
        else if (e == "quot") o += '"'; else if (e == "apos") o += '\'';
        else if (! e.empty() && e[0] == '#') { const long c = std::strtol (e.c_str() + (e.size() > 1 && e[1] == 'x' ? 2 : 1), nullptr, e.size() > 1 && e[1] == 'x' ? 16 : 10); o += (c > 0 && c < 128) ? (char) c : '?'; }
        else { o += s.substr (i, semi - i + 1); }
        i = semi;
    }
    s.swap (o);
}

inline void trim (std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace ((unsigned char) s[a])) ++a;
    while (b > a && std::isspace ((unsigned char) s[b - 1])) --b;
    s = s.substr (a, b - a);
}

struct Parser
{
    const std::string& s;
    size_t p = 0;
    int depth = 0;

    void skipMisc()
    {
        for (;;)
        {
            while (p < s.size() && s[p] != '<') ++p;
            if (p + 1 >= s.size()) return;
            if (s.compare (p, 4, "<!--") == 0) { const size_t e = s.find ("-->", p); p = e == std::string::npos ? s.size() : e + 3; continue; }
            if (s[p + 1] == '?' || s[p + 1] == '!') { const size_t e = s.find ('>', p); p = e == std::string::npos ? s.size() : e + 1; continue; }
            return;
        }
    }

    // p at '<' of a start tag
    std::unique_ptr<Node> element()
    {
        if (++depth > 32) return nullptr;
        auto n = std::make_unique<Node>();
        ++p;
        while (p < s.size() && ! std::isspace ((unsigned char) s[p]) && s[p] != '>' && s[p] != '/') n->tag += s[p++];
        while (p < s.size() && s[p] != '>') ++p;             // attributes are not needed
        if (p >= s.size()) return nullptr;
        const bool selfClosing = s[p - 1] == '/';
        ++p;
        if (selfClosing) { --depth; return n; }
        for (;;)
        {
            const size_t lt = s.find ('<', p);
            if (lt == std::string::npos) return nullptr;
            if (n->kids.empty()) n->text.append (s, p, lt - p);
            p = lt;
            if (s.compare (p, 4, "<!--") == 0) { const size_t e = s.find ("-->", p); if (e == std::string::npos) return nullptr; p = e + 3; continue; }
            if (s.compare (p, 9, "<![CDATA[") == 0) { const size_t e = s.find ("]]>", p); if (e == std::string::npos) return nullptr; n->text.append (s, p + 9, e - p - 9); p = e + 3; continue; }
            if (p + 1 < s.size() && s[p + 1] == '/')
            {
                const size_t e = s.find ('>', p);
                if (e == std::string::npos) return nullptr;
                p = e + 1;
                trim (n->text);
                decode (n->text);
                --depth;
                return n;
            }
            if (p + 1 < s.size() && (s[p + 1] == '?' || s[p + 1] == '!')) { const size_t e = s.find ('>', p); if (e == std::string::npos) return nullptr; p = e + 1; continue; }
            auto k = element();
            if (! k) return nullptr;
            n->kids.push_back (std::move (k));
        }
    }
};
} // namespace detail

inline std::unique_ptr<Node> parseXml (const std::string& text)
{
    detail::Parser ps { text };
    ps.skipMisc();
    if (ps.p >= text.size()) return nullptr;
    return ps.element();
}

// ------------------------------------------------------------------ program decoding

inline bool startsWith (const std::string& s, const char* pre) { return s.compare (0, std::strlen (pre), pre) == 0; }

inline int suffixNumber (const std::string& tag, const char* pre)
{
    const size_t n = std::strlen (pre);
    if (tag.size() <= n || ! startsWith (tag, pre)) return -1;
    for (size_t i = n; i < tag.size(); ++i) if (! std::isdigit ((unsigned char) tag[i])) return -1;
    return std::atoi (tag.c_str() + n);
}

inline void parseFloats (const std::string& text, std::vector<float>& out, size_t maxCount)
{
    out.clear();
    const char* c = text.c_str();
    while (*c && out.size() < maxCount)
    {
        char* end = nullptr;
        const float v = std::strtof (c, &end);
        if (end == c) { ++c; continue; }
        out.push_back (std::isfinite (v) ? std::clamp (v, 0.0f, 1.0f) : 0.0f);
        c = end;
    }
}

// Default normalised values for one effect (Glitch 2's "init" state).
inline void defaultValues (float (&v)[kDevices][kSlots])
{
    static const float common[7] = { 0.5f, 1.0f, 0.5f, 0.5f, 0.0f, 0.5f, 0.2f };
    for (int d = 0; d < kDevices; ++d)
    {
        for (int s = 0; s < kSlots; ++s) v[d][s] = 0.0f;
        for (int s = 0; s < 7; ++s) v[d][s] = common[s];
    }
}

inline bool decodeScene (const Node& sn, Scene& sc)
{
    defaultValues (sc.values);
    std::vector<float> f;
    parseFloats (sn.str ("ParameterValues"), f, 10 + 20 * (kDevices - 1));
    if (f.size() < 10) return false;
    for (int s = 0; s < 10; ++s) sc.values[0][s] = f[(size_t) s];
    for (int d = 1; d < kDevices; ++d)
    {
        const size_t base = 10 + 20 * (size_t) (d - 1);
        if (base + 20 > f.size()) break;             // 10-effect files have no Shuffler
        for (int s = 0; s < kSlots; ++s) sc.values[d][s] = f[base + (size_t) s];
    }

    Pattern& pt = sc.pattern;
    pt.clear();
    if (const Node* seq = sn.child ("Sequencer"))
    {
        pt.beats = std::clamp ((int) seq->num ("NumBeats", 4), 1, 8);
        pt.stepsPerBeat = std::clamp ((int) seq->num ("NumStepsPerBeat", 4), 1, 8);
        pt.loop = seq->flag ("LoopEnabled", true);
        for (auto& k : seq->kids)
        {
            const int d = suffixNumber (k->tag, "Sequence");
            if (d < 0 || d >= kDevices) continue;
            for (int i = 0; i < kMaxSteps && i < (int) k->text.size(); ++i)
            {
                const char c = k->text[(size_t) i];
                pt.lanes[d][i] = (c == '*' || c == '+') ? c : '-';
            }
            // a held step with no start in front of it starts a note
            for (int i = 0; i < kMaxSteps; ++i)
                if (pt.lanes[d][i] == '+' && (i == 0 || pt.lanes[d][i - 1] == '-')) pt.lanes[d][i] = '*';
        }
    }
    const double seed = sn.num ("Seed", 1.0);
    pt.seed = (uint32_t) (seed > 0 ? std::fmod (seed, 4294967296.0) : 1.0);
    std::vector<float> g;
    parseFloats (sn.str ("GaterVolumeSteps"), g, 16);
    for (size_t i = 0; i < g.size(); ++i) pt.gater[i] = g[i];
    return true;
}

inline void decodeOrder (const std::string& text, int (&order)[kDevices])
{
    int out[kDevices], n = 0;
    bool seen[kDevices] = {};
    const char* c = text.c_str();
    while (*c && n < kDevices)
    {
        char* end = nullptr;
        const long v = std::strtol (c, &end, 10);
        if (end == c) { ++c; continue; }
        c = end;
        if (v >= 0 && v < kDevices && ! seen[v]) { seen[v] = true; out[n++] = (int) v; }
    }
    for (int d = 0; d < kDevices; ++d) if (! seen[d]) out[n++] = d;   // e.g. no Shuffler in old files
    for (int i = 0; i < kDevices; ++i) order[i] = out[i];
}

inline bool decodeProgram (const Node& pn, Program& pr, const std::string& fallbackName)
{
    pr.name = pn.str ("Name", fallbackName);
    if (pr.name.empty()) pr.name = fallbackName;
    pr.masterMix = (float) std::clamp (pn.num ("MasterMix", 1.0), 0.0, 1.0);
    pr.masterPan = (float) std::clamp (pn.num ("MasterPanning", 0.5), 0.0, 1.0);
    pr.masterVolume = (float) std::clamp (pn.num ("MasterVolume", 0.5), 0.0, 1.0);
    pr.softClip = pn.flag ("SoftClip", false);
    int order[kDevices];
    decodeOrder (pn.str ("DeviceOrder", "0 1 2 3 4 5 6 7 8 9 10"), order);

    std::vector<std::pair<int, const Node*>> found;
    for (auto& k : pn.kids)
    {
        const int n = suffixNumber (k->tag, "Scene");
        if (n >= 0) found.push_back ({ n, k.get() });
    }
    std::sort (found.begin(), found.end(), [] (auto& a, auto& b) { return a.first < b.first; });
    const int activeNumber = (int) pn.num ("ActiveSceneIndex", 0);
    for (auto& f : found)
    {
        if (pr.scenes.size() >= 128) break;
        Scene sc;
        if (! decodeScene (*f.second, sc)) continue;
        sc.index = f.first;
        std::memcpy (sc.pattern.order, order, sizeof (order));
        if (f.first == activeNumber) pr.activeScene = (int) pr.scenes.size();
        pr.scenes.push_back (sc);
    }
    return ! pr.scenes.empty();
}

inline bool readFile (const std::string& path, std::string& out, size_t maxBytes = 8u << 20)
{
    out.clear();
    std::FILE* f = std::fopen (path.c_str(), "rb");
    if (f == nullptr) return false;
    char buf[16384];
    size_t n;
    while ((n = std::fread (buf, 1, sizeof (buf), f)) > 0 && out.size() < maxBytes) out.append (buf, n);
    std::fclose (f);
    return ! out.empty() && out.size() < maxBytes;
}

inline std::string baseName (const std::string& path)
{
    std::string n = path.substr (path.find_last_of ('/') + 1);
    const size_t dot = n.find_last_of ('.');
    return dot == std::string::npos ? n : n.substr (0, dot);
}

// Programs from a .g2prg (one) or .g2bnk (several). Empty on failure.
inline std::vector<Program> programsFromText (const std::string& text, const std::string& name)
{
    std::vector<Program> out;
    auto root = parseXml (text);
    if (! root) return out;
    if (root->tag == "GlitchProgram")
    {
        Program p;
        if (decodeProgram (*root, p, name)) out.push_back (std::move (p));
    }
    else if (root->tag == "GlitchDocument")
    {
        std::vector<std::pair<int, const Node*>> found;
        for (auto& k : root->kids)
        {
            const int n = suffixNumber (k->tag, "Program");
            if (n >= 0) found.push_back ({ n, k.get() });
        }
        std::sort (found.begin(), found.end(), [] (auto& a, auto& b) { return a.first < b.first; });
        for (auto& f : found)
        {
            if (out.size() >= 128) break;
            Program p;
            if (decodeProgram (*f.second, p, name + " " + std::to_string (f.first + 1))) out.push_back (std::move (p));
        }
    }
    return out;
}

inline std::vector<Program> programsFromFile (const std::string& path)
{
    std::string text;
    if (! readFile (path, text)) return {};
    return programsFromText (text, baseName (path));
}

inline std::string lower (std::string s) { for (auto& c : s) c = (char) std::tolower ((unsigned char) c); return s; }

inline bool isPresetFile (const std::string& name)
{
    const std::string l = lower (name);
    auto ends = [&] (const char* e) { const size_t n = std::strlen (e); return l.size() > n && l.compare (l.size() - n, n, e) == 0; };
    return ends (".g2prg") || ends (".g2bnk");
}

// Every .g2prg / .g2bnk under a folder (a few levels deep), sorted by path. Skips macOS "._" files.
inline void findPresets (const std::string& dir, std::vector<std::string>& out, size_t maxFiles, int depth = 0)
{
    if (depth > 4 || out.size() >= maxFiles) return;
    DIR* d = opendir (dir.c_str());
    if (d == nullptr) return;
    std::vector<std::string> files, dirs;
    while (dirent* e = readdir (d))
    {
        const std::string n = e->d_name;
        if (n.empty() || n[0] == '.' || n == "__MACOSX") continue;
        const std::string full = dir + "/" + n;
        struct stat st {};
        if (stat (full.c_str(), &st) != 0) continue;
        if (S_ISDIR (st.st_mode)) dirs.push_back (full);
        else if (isPresetFile (n)) files.push_back (full);
    }
    closedir (d);
    std::sort (files.begin(), files.end());
    std::sort (dirs.begin(), dirs.end());
    for (auto& f : files) { if (out.size() >= maxFiles) return; out.push_back (f); }
    for (auto& s : dirs) findPresets (s, out, maxFiles, depth + 1);
}
} // namespace g2
