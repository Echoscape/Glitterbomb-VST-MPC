// Glitter Bomb - an MPC insert effect by ECHOSCAPE that plays Glitch 2 presets.
//
// Reads Glitch 2 programs (.g2prg) and banks (.g2bnk) from:
//   <plugin>/Content/Banks/                 (the factory bank that ships with the plugin)
//   <drive>/Glitch 2 Presets/               (copy your own presets here, sub-folders are fine)
// and plays them with a lane sequencer locked to the MPC's transport: ten glitch effects
// (Modulator, Tape Stop, Retrigger, Reverser, Stretcher, Lofi, Distortion, Gater, Delay,
// Shuffler) plus the Randomizer lane, each with its own filter / mix / pan / volume.
//
// Effects on the MPC get no MIDI, so Glitch's MIDI-note scenes are picked with the Scene knob,
// and effects can be held by hand from the LANES page (works with the transport stopped).
//
// Threads: presets are parsed on the host's parameter thread (parameterChanged). The audio
// thread only reads parameter atomics and a seqlock-copied Pattern - no locks in process().

#include "mpc_plugin.h"
#include "GlitchEngine.h"

#include <atomic>
#include <mutex>

namespace {

enum Fixed
{
    kOutput = 0, kBank, kProgram, kScene, kMix, kPan, kVolume, kSoftClip, kBeats, kStepsPerBeat, kTrigger,
    kFirstDevice
};

constexpr int kMaxFiles = 2048;
constexpr int kMaxPrograms = 128;
constexpr int kMaxScenes = 128;
constexpr int kLaneParts = 4;          // two beats per label
constexpr int kWindow = 16;            // steps shown at once on the LANES pages
constexpr int kStepPages = g2::kMaxSteps / kWindow;

std::string parentDir (const std::string& p)
{
    const size_t i = p.find_last_of ('/');
    return (i == std::string::npos || i == 0) ? std::string() : p.substr (0, i);
}

std::string lowerId (const char* s)
{
    std::string o;
    for (; *s; ++s) o += (*s == ' ' || *s == '/') ? '_' : (char) std::tolower ((unsigned char) *s);
    return o;
}

// Pattern hand-off from the parameter thread to the audio thread without locks.
struct PatternBox
{
    std::atomic<uint32_t> version { 0 };
    g2::Pattern data;

    void write (const g2::Pattern& p)          // single writer (guarded by the plugin's mutex)
    {
        version.fetch_add (1, std::memory_order_acq_rel);      // odd: writing
        std::atomic_thread_fence (std::memory_order_release);
        std::memcpy (static_cast<void*> (&data), &p, sizeof (p));
        std::atomic_thread_fence (std::memory_order_release);
        version.fetch_add (1, std::memory_order_acq_rel);      // even: done
    }
    bool read (g2::Pattern& out) const
    {
        const uint32_t v1 = version.load (std::memory_order_acquire);
        if (v1 & 1u) return false;
        std::atomic_thread_fence (std::memory_order_acquire);
        std::memcpy (static_cast<void*> (&out), &data, sizeof (out));
        std::atomic_thread_fence (std::memory_order_acquire);
        return version.load (std::memory_order_acquire) == v1;
    }
};

} // namespace

class GlitterBomb : public mpc::Plugin
{
public:
    GlitterBomb() : mpc::Plugin (makeInfo())
    {
        addParam (mpc::floatParam ("output", "Output", -24.0f, 12.0f, 0.0f, "dB", 1));
        addParam (mpc::intParam ("bank", "Bank", 1, kMaxFiles, 1));
        addParam (mpc::intParam ("program", "Program", 1, kMaxPrograms, 1));
        addParam (mpc::intParam ("scene", "Scene", 1, kMaxScenes, 1));
        addParam (mpc::floatParam ("mix", "Master Mix", 0.0f, 100.0f, 100.0f, "%", 0));
        addParam (mpc::floatParam ("pan", "Master Pan", -100.0f, 100.0f, 0.0f, "%", 0));
        addParam (mpc::floatParam ("volume", "Master Vol", 0.0f, 200.0f, 100.0f, "%", 0));
        addParam (mpc::boolParam ("softclip", "Soft Clip", false));
        addParam (mpc::intParam ("beats", "Beats", 1, 8, 4));
        addParam (mpc::intParam ("steps", "Steps/Beat", 1, 8, 4));
        addParam (mpc::intParam ("trigger", "Hold", 0, g2::kDevices, 0));

        for (auto& row : slotParam) for (auto& v : row) v = -1;
        float defaults[g2::kDevices][g2::kSlots];
        g2::defaultValues (defaults);
        // Glitch 2's init values for the effect-specific slots
        static const float init[g2::kDevices][7] = {
            {}, { 0.0878f, 1.0f, 0.0f, 0.5f, 0.008f, 0.0982f, 0.5f }, { 0.5f, 0.0f, 0.3333f, 0.0f },
            { 0.3333f, 0.6667f, 0.6667f, 0.5f, 0.0f }, { 0.5f, 0.3333f, 0.0f, 1.0f },
            { 0.25f, 0.2424f, 0.5f, 0.5f, 0.008f, 0.0982f, 0.0f }, { 0.8516f, 0.5833f, 0.0f, 0.5f, 0.008f, 0.0982f },
            { 0.0f, 0.2f, 0.5f, 0.75f, 0.0f }, { 0.05f, 0.5f, 0.3333f }, { 0.3333f, 0.3333f, 0.5f, 0.5f, 0.5f, 0.5f, 1.0f },
            { 0.3333f, 0.3333f, 0.0f, 1.0f, 0.1429f, 0.0f, 0.0f } };
        for (int d = 1; d < g2::kDevices; ++d)
            for (int k = 0; k < 7; ++k) defaults[d][7 + k] = init[d][k];

        for (int d = 1; d < g2::kDevices; ++d)
        {
            const std::string pre = gb::shortName (d);
            auto add = [&] (const gb::Slot& s)
            {
                const std::string id = lowerId (pre.c_str()) + "_" + s.id;
                const std::string name = pre + " " + s.name;
                names.push_back (std::make_unique<std::string> (id));
                names.push_back (std::make_unique<std::string> (name));
                const char* idc = names[names.size() - 2]->c_str();
                const char* nmc = names.back()->c_str();
                mpc::Param p = s.fmt == gb::Fmt::Choice
                    ? mpc::choiceParam (idc, nmc, s.choices, gb::choiceOf (defaults[d][s.slot], (int) s.choices.size()))
                    : mpc::floatParam (idc, nmc, 0.0f, 1.0f, defaults[d][s.slot], "", 3);
                slotParam[d][s.slot] = numParams();
                slotDesc[d][s.slot] = &s;
                addParam (p);
            };
            static const gb::Slot weight { 0, "weight", "Weight", gb::Fmt::Pct };
            for (auto& s : gb::deviceSlots (d)) add (s);
            for (auto& s : gb::commonSlots()) add (s);
            add (weight);
        }
        firstMute = numParams();
        for (int d = 0; d < g2::kDevices; ++d)
        {
            names.push_back (std::make_unique<std::string> (std::string ("mute_") + lowerId (gb::shortName (d))));
            names.push_back (std::make_unique<std::string> (std::string (gb::shortName (d)) + " Mute"));
            addParam (mpc::boolParam (names[names.size() - 2]->c_str(), names.back()->c_str(), false));
        }
        // each lane is shown as kLaneParts labels of two beats each (the MPC shows at most 31
        // characters per value), which also keeps the beats lined up from lane to lane
        firstLane = numParams();
        for (int d = 0; d < g2::kDevices; ++d)
            for (int k = 0; k < kLaneParts; ++k)
            {
                const std::string id = std::string ("lane_") + lowerId (gb::shortName (d)) + "_" + std::to_string (k + 1);
                const std::string nm = std::string ("Lane ") + gb::shortName (d) + " " + std::to_string (k + 1);
                mpc::Param p = mpc::intParam (id.c_str(), nm.c_str(), 0, 999, 0);
                p.automatable = false;
                addParam (p);
            }
        // 1.1: step editing. The 16 step buttons of each lane show a window of the pattern
        // (Step Page picks which 16 of up to 64 steps); per lane a momentary Random button,
        // a Tie switch (adjacent steps play as one held note) and a Density for Random.
        stepPageParam = numParams();
        addParam (mpc::choiceParam ("step_page", "Step Page", { "1-16", "17-32", "33-48", "49-64" }, 0));
        playheadParam = numParams();
        {
            std::vector<std::string> ph { "-" };
            for (int k = 1; k <= kWindow; ++k) ph.push_back (std::to_string (k));
            mpc::Param p = mpc::choiceParam ("playhead", "Playhead", ph, 0);
            p.automatable = false;
            addParam (p);
        }
        firstRnd = numParams();
        for (int d = 0; d < g2::kDevices; ++d)
        {
            const std::string sn = gb::shortName (d), id = lowerId (sn.c_str());
            addParam (mpc::boolParam (keep (id + "_random"), keep (sn + " Random"), false));
        }
        firstTie = numParams();
        for (int d = 0; d < g2::kDevices; ++d)
        {
            const std::string sn = gb::shortName (d), id = lowerId (sn.c_str());
            addParam (mpc::boolParam (keep (id + "_tie"), keep (sn + " Tie"), true));
        }
        firstDensity = numParams();
        for (int d = 0; d < g2::kDevices; ++d)
        {
            const std::string sn = gb::shortName (d), id = lowerId (sn.c_str());
            addParam (mpc::floatParam (keep (id + "_density"), keep (sn + " Density"), 0.0f, 100.0f, 30.0f, "%", 0));
        }
        firstStep = numParams();
        for (int d = 0; d < g2::kDevices; ++d)
        {
            const std::string sn = gb::shortName (d), id = lowerId (sn.c_str());
            for (int k = 0; k < kWindow; ++k)
            {
                mpc::Param p = mpc::boolParam (keep (id + "_step" + std::to_string (k + 1)), keep (sn + " Step " + std::to_string (k + 1)), false);
                p.automatable = false;
                addParam (p);
            }
        }
        kNumParams = numParams();

        scanLibrary();
        addProgram ("Init", currentValues());
        if (! files.empty()) set (kBank, 1.0f);            // loads bank 1 / program 1 (parameterChanged)
        if (loadedBank < 0) applyEmpty();
    }

    void prepare (double sampleRate, int) override
    {
        engine.prepare (sampleRate);
        outGain = std::pow (10.0f, get (kOutput) / 20.0f);
    }

    void reset() override { engine.reset(); }

    void process (mpc::ProcessContext& ctx) override
    {
        if (ctx.numInputs < 2 || ctx.numOutputs < 2 || ctx.inputs == nullptr) return;
        const int n = ctx.numFrames;
        const auto& t = ctx.transport;
        const double bpm = (t.valid && t.tempoValid) ? mpc::clamp (t.bpm, 20.0, 400.0) : 120.0;
        const bool playing = t.valid && t.playing && t.ppqValid;
        const double ppq = playing ? t.ppqPos : 0.0;

        g2::Pattern fresh;
        if (patternBox.read (fresh)) pattern = fresh;          // keep the last good copy otherwise
        pattern.beats = getInt (kBeats);
        pattern.stepsPerBeat = getInt (kStepsPerBeat);

        for (int d = 0; d < g2::kDevices; ++d)
        {
            for (int sl = 0; sl < g2::kSlots; ++sl)
                if (slotParam[d][sl] >= 0) settings.v[d][sl] = getNormalised (slotParam[d][sl]);
            settings.mute[d] = getBool (firstMute + d);
        }
        settings.trigger = getInt (kTrigger);
        settings.masterMix = getNormalised (kMix);
        settings.masterPan = getNormalised (kPan);
        settings.masterVolume = getNormalised (kVolume);
        settings.softClip = getBool (kSoftClip);

        engine.process (ctx.inputs[0], ctx.inputs[1], ctx.outputs[0], ctx.outputs[1], n, ppq, playing, bpm, settings, pattern);

        // playhead for the step buttons (0 = stopped or outside the shown 16 steps)
        int hold = holdPlayhead.load (std::memory_order_relaxed);
        if (hold > 0) holdPlayhead.store (std::max (0, hold - n), std::memory_order_relaxed);
        else
        {
            int ph = 0;
            if (playing)
            {
                const int steps = pattern.numSteps();
                const int cur = (int) std::floor (ppq * (double) pattern.stepsPerBeat) % std::max (1, steps);
                const int rel = cur - getInt (stepPageParam) * kWindow;
                if (cur >= 0 && rel >= 0 && rel < kWindow) ph = rel + 1;
            }
            if (ph != lastPlayhead) { lastPlayhead = ph; set (playheadParam, (float) ph); }
        }

        const float target = std::pow (10.0f, get (kOutput) / 20.0f);
        const float step = (target - outGain) / (float) (n > 0 ? n : 1);
        for (int i = 0; i < n; ++i)
        {
            outGain += step;
            ctx.outputs[0][i] = safety (ctx.outputs[0][i] * outGain);
            ctx.outputs[1][i] = safety (ctx.outputs[1][i] * outGain);
        }
        outGain = target;

        // Lane labels: their value is a fingerprint of what they show (pattern, length, mutes), so the
        // MPC redraws them when that changes and saved projects stay identical.
        const int key = patternTick.load (std::memory_order_relaxed);
        int sig = key * 131 + getInt (kBeats) * 17 + getInt (kStepsPerBeat);
        for (int d = 0; d < g2::kDevices; ++d) sig = sig * 3 + (getBool (firstMute + d) ? 1 : 0);
        if (sig != lastLaneKey)
        {
            lastLaneKey = sig;
            for (int d = 0; d < g2::kDevices; ++d)
                for (int k = 0; k < kLaneParts; ++k)
                {
                    uint32_t h = 2166136261u ^ (uint32_t) (getInt (kBeats) * 8 + getInt (kStepsPerBeat) + k * 977) ^ (getBool (firstMute + d) ? 0x5bd1e995u : 0u);
                    for (int i = 0; i < g2::kMaxSteps; ++i) h = (h ^ (uint8_t) pattern.lanes[d][i]) * 16777619u;
                    set (firstLane + d * kLaneParts + k, (float) (h % 1000u));
                }
        }
    }

    // ------------------------------------------------------------------ presets

    void parameterChanged (int index, float plain) override
    {
        if (kNumParams == 0) return;
        if (index == stepPageParam) { syncSteps(); return; }
        if (index >= firstStep && index < firstStep + g2::kDevices * kWindow)
        {
            if (applying) return;
            const int d = (index - firstStep) / kWindow, k = (index - firstStep) % kWindow;
            editStep (d, getInt (stepPageParam) * kWindow + k, plain >= 0.5f);
            return;
        }
        if (index >= firstRnd && index < firstRnd + g2::kDevices)
        {
            if (plain >= 0.5f && ! applying) randomizeLane (index - firstRnd);   // momentary: acts on press
            return;
        }
        if (index >= firstTie && index < firstTie + g2::kDevices)
        {
            if (! applying) retieLane (index - firstTie, plain >= 0.5f);
            return;
        }
        if (index != kBank && index != kProgram && index != kScene) return;   // audio thread sets the lane labels
        if (applying || kNumParams == 0) return;
        const int v = (int) std::lround (plain);
        if (index == kBank) selectBank (files.empty() ? -1 : wrap (v - 1, (int) files.size()));
        else if (index == kProgram) selectProgram (v - 1, false);
        else if (index == kScene) selectScene (v - 1);
    }

    bool formatValue (int index, float plain, std::string& out) override
    {
        const int v = (int) std::lround (plain);
        if (index == kBank)
        {
            if (files.empty()) { out = "No presets"; return true; }
            out = std::to_string (v) + " " + fileNames[(size_t) wrap (v - 1, (int) files.size())];
            return true;
        }
        if (index == kProgram || index == kScene)
        {
            std::lock_guard<std::mutex> lock (mutex);
            if (programs.empty()) { out = "-"; return true; }
            const int pi = index == kProgram ? wrap (v - 1, (int) programs.size()) : loadedProgram;
            if (pi < 0 || pi >= (int) programs.size()) { out = "-"; return true; }
            const g2::Program& pr = programs[(size_t) pi];
            if (index == kProgram) { out = std::to_string (v) + " " + pr.name; return true; }
            const int si = wrap (v - 1, (int) pr.scenes.size());
            out = std::to_string (si + 1) + "/" + std::to_string (pr.scenes.size()) + "  (Scene " + std::to_string (pr.scenes[(size_t) si].index) + ")";
            return true;
        }
        if (index >= firstStep && index < firstStep + g2::kDevices * kWindow)
        {
            const int d = (index - firstStep) / kWindow, k = (index - firstStep) % kWindow;
            const int i = getInt (stepPageParam) * kWindow + k;
            std::lock_guard<std::mutex> lock (mutex);
            const char c = uiPattern.lanes[d][i];
            out = std::string ("Step ") + std::to_string (i + 1) + (c == '*' ? " hit" : c == '+' ? " held" : " off");
            return true;
        }
        if (index == kTrigger)
        {
            out = v <= 0 ? std::string ("Off") : std::string (g2::deviceName (v - 1));
            return true;
        }
        if (index >= firstLane && index < firstLane + g2::kDevices * kLaneParts)
        {
            out = laneText ((index - firstLane) / kLaneParts, (index - firstLane) % kLaneParts);
            return true;
        }
        if (index >= kFirstDevice && index < firstMute)
        {
            for (int d = 1; d < g2::kDevices; ++d)
                for (int sl = 0; sl < g2::kSlots; ++sl)
                    if (slotParam[d][sl] == index)
                    {
                        float dv[g2::kSlots];
                        for (int k = 0; k < g2::kSlots; ++k) dv[k] = slotParam[d][k] >= 0 ? getNormalised (slotParam[d][k]) : 0.0f;
                        out = gb::describe (*slotDesc[d][sl], param (index).toNormalised (plain), dv);
                        return true;
                    }
        }
        return false;
    }

    // State: bank file name (so projects survive presets being added) + the loaded pattern.
    void saveExtraState (std::vector<uint8_t>& out) override
    {
        std::lock_guard<std::mutex> lock (mutex);
        const std::string name = (loadedBank >= 0 && loadedBank < (int) files.size()) ? relName (files[(size_t) loadedBank]) : std::string();
        out.clear();
        const char magic[4] = { 'G', 'B', '0', '1' };
        out.insert (out.end(), magic, magic + 4);
        const uint32_t len = (uint32_t) name.size(), psize = (uint32_t) sizeof (g2::Pattern);
        out.insert (out.end(), (const uint8_t*) &len, (const uint8_t*) &len + 4);
        out.insert (out.end(), name.begin(), name.end());
        out.insert (out.end(), (const uint8_t*) &psize, (const uint8_t*) &psize + 4);
        out.insert (out.end(), (const uint8_t*) &uiPattern, (const uint8_t*) &uiPattern + sizeof (g2::Pattern));
    }

    void loadExtraState (const uint8_t* data, size_t size) override
    {
        holdPlayhead.store (44100 * 3, std::memory_order_relaxed);     // keep the restored playhead value for a moment
        if (size < 12 || std::memcmp (data, "GB01", 4) != 0) return;
        uint32_t len = 0, psize = 0;
        std::memcpy (&len, data + 4, 4);
        if (8 + (size_t) len + 4 > size) return;
        const std::string name (reinterpret_cast<const char*> (data + 8), len);
        std::memcpy (&psize, data + 8 + len, 4);
        const size_t at = 12 + (size_t) len;

        // the saved bank moved to a different slot: point the Bank knob at it without re-applying
        const int cur = files.empty() ? -1 : wrap (getInt (kBank) - 1, (int) files.size());
        if (! name.empty() && cur >= 0 && relName (files[(size_t) cur]) != name)
            for (size_t i = 0; i < files.size(); ++i)
                if (relName (files[i]) == name)
                {
                    const int prog = loadedProgram, scene = loadedScene;
                    loadFile ((int) i);
                    loadedProgram = prog; loadedScene = scene;
                    applying = true; set (kBank, (float) (i + 1)); applying = false;
                    break;
                }
        if (psize == sizeof (g2::Pattern) && at + psize <= size)
        {
            g2::Pattern p;
            std::memcpy (static_cast<void*> (&p), data + at, psize);
            for (auto& lane : p.lanes) for (auto& c : lane) if (c != '*' && c != '+') c = '-';
            for (int i = 0; i < g2::kDevices; ++i) p.order[i] = std::clamp (p.order[i], 0, g2::kDevices - 1);
            for (auto& g : p.gater) g = std::isfinite (g) ? std::clamp (g, 0.0f, 1.0f) : 0.0f;
            publish (p);
        }
    }

    int kNumParams = 0;

private:
    // transparent below -2 dBFS, rounds peaks off above it, never exceeds 1.0
    static float safety (float x)
    {
        const float a = std::fabs (x), knee = 0.8f;
        if (a <= knee) return x;
        const float over = (a - knee) / (1.0f - knee);
        const float y = knee + (1.0f - knee) * (over / (1.0f + over));
        return x < 0 ? -y : y;
    }

    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo info;
        info.name = "Glitter Bomb";
        info.vendor = "ECHOSCAPE";
        info.uniqueId = MPC_FOURCC ('E', 'g', 'B', 'm');
        info.version = 1100;
        info.isInstrument = false;
        info.numInputs = 2;
        info.numOutputs = 2;
        info.tailSamples = 44100 * 6;       // delay feedback tails
        return info;
    }

    std::vector<float> currentValues() const
    {
        std::vector<float> v;
        for (int i = 0; i < numParams(); ++i) v.push_back (get (i));
        return v;
    }

    // "<drive>/VST2 Plugins/Glitter Bomb" -> "<drive>"
    void scanLibrary()
    {
        g2::findPresets (mpc::contentPath ("Banks"), files, kMaxFiles);
        const std::string vstFolder = parentDir (mpc::pluginFolder());
        const size_t slash = vstFolder.find_last_of ('/');
        if (slash != std::string::npos && vstFolder.substr (slash + 1) == "VST2 Plugins")
        {
            const std::string drive = parentDir (vstFolder);
            g2::findPresets (drive + "/Glitch 2 Presets", files, kMaxFiles);
            g2::findPresets (drive + "/Glitch2 Presets", files, kMaxFiles);
        }
        for (auto& f : files) fileNames.push_back (g2::baseName (f));
        mpc::log ("Glitter Bomb: %d preset files", (int) files.size());
    }

    static std::string relName (const std::string& path)
    {
        const size_t a = path.find_last_of ('/');
        if (a == std::string::npos || a == 0) return path;
        const size_t b = path.find_last_of ('/', a - 1);
        return b == std::string::npos ? path : path.substr (b + 1);
    }

    bool loadFile (int fileIndex)        // call with mutex NOT held
    {
        if (fileIndex < 0 || fileIndex >= (int) files.size()) return false;
        auto progs = g2::programsFromFile (files[(size_t) fileIndex]);
        std::lock_guard<std::mutex> lock (mutex);
        programs = std::move (progs);
        loadedBank = fileIndex;
        loadedProgram = loadedScene = -1;
        if (programs.empty()) mpc::log ("Glitter Bomb: could not read %s", files[(size_t) fileIndex].c_str());
        return ! programs.empty();
    }

    void selectBank (int fileIndex)
    {
        if (fileIndex == loadedBank) return;
        loadFile (fileIndex);
        selectProgram (0, true);
    }

    // Knob values past the end wrap around, so any value the host sends is kept as it is.
    static int wrap (int i, int n) { return n <= 0 ? 0 : ((i % n) + n) % n; }

    void selectProgram (int prog, bool moveKnob)
    {
        int scene = 0;
        {
            std::lock_guard<std::mutex> lock (mutex);
            if (programs.empty()) return;
            prog = wrap (prog, (int) programs.size());
            if (prog == loadedProgram) return;
            scene = programs[(size_t) prog].activeScene;
            loadedProgram = prog;
            loadedScene = -1;
        }
        applying = true;
        if (moveKnob) { set (kProgram, (float) (prog + 1)); notifyHostParameterChanged (kProgram); }
        set (kScene, (float) (scene + 1)); notifyHostParameterChanged (kScene);
        applying = false;
        selectScene (scene);
    }

    void selectScene (int scene)
    {
        g2::Program pr;
        {
            std::lock_guard<std::mutex> lock (mutex);
            if (programs.empty() || loadedProgram < 0) return;
            const g2::Program& cur = programs[(size_t) loadedProgram];
            scene = wrap (scene, (int) cur.scenes.size());
            if (scene == loadedScene) return;
            loadedScene = scene;
            pr.name = cur.name; pr.masterMix = cur.masterMix; pr.masterPan = cur.masterPan;
            pr.masterVolume = cur.masterVolume; pr.softClip = cur.softClip;
            pr.scenes.push_back (cur.scenes[(size_t) scene]);
        }
        applyScene (pr, pr.scenes[0]);
    }

    void setAndNotify (int index, float norm)
    {
        setNormalised (index, norm);
        notifyHostParameterChanged (index);
    }

    void applyScene (const g2::Program& pr, const g2::Scene& sc)
    {
        applying = true;
        for (int d = 1; d < g2::kDevices; ++d)
            for (int sl = 0; sl < g2::kSlots; ++sl)
                if (slotParam[d][sl] >= 0) setAndNotify (slotParam[d][sl], sc.values[d][sl]);
        setAndNotify (kMix, pr.masterMix);
        setAndNotify (kPan, pr.masterPan);
        setAndNotify (kVolume, pr.masterVolume);
        set (kSoftClip, pr.softClip ? 1.0f : 0.0f); notifyHostParameterChanged (kSoftClip);
        set (kBeats, (float) sc.pattern.beats); notifyHostParameterChanged (kBeats);
        set (kStepsPerBeat, (float) sc.pattern.stepsPerBeat); notifyHostParameterChanged (kStepsPerBeat);
        // Tie on where the preset holds notes over several steps, off where every step is its own hit
        for (int d = 0; d < g2::kDevices; ++d)
        {
            bool held = false;
            for (int i = 0; i < g2::kMaxSteps; ++i) held |= sc.pattern.lanes[d][i] == '+';
            set (firstTie + d, held ? 1.0f : 0.0f); notifyHostParameterChanged (firstTie + d);
        }
        applying = false;
        publish (sc.pattern);
        syncSteps();
        requestDisplayUpdate();
    }

    // ------------------------------------------------------------------ step editing (parameter thread)

    // Shows the current window of the pattern on the step buttons.
    void syncSteps()
    {
        g2::Pattern p;
        { std::lock_guard<std::mutex> lock (mutex); p = uiPattern; }
        const int base = getInt (stepPageParam) * kWindow;
        applying = true;
        for (int d = 0; d < g2::kDevices; ++d)
            for (int k = 0; k < kWindow; ++k)
            {
                const float v = p.lanes[d][base + k] != '-' ? 1.0f : 0.0f;
                const int idx = firstStep + d * kWindow + k;
                if (get (idx) != v) { set (idx, v); notifyHostParameterChanged (idx); }
            }
        applying = false;
    }

    // Turns step i of lane d on or off. With Tie on, a step next to a note joins it.
    void editStep (int d, int i, bool on)
    {
        if (i < 0 || i >= g2::kMaxSteps) return;
        g2::Pattern p;
        { std::lock_guard<std::mutex> lock (mutex); p = uiPattern; }
        char* lane = p.lanes[d];
        const bool tie = getBool (firstTie + d);
        if (on)
        {
            if (lane[i] != '-') return;
            lane[i] = (tie && i > 0 && lane[i - 1] != '-') ? '+' : '*';
            if (tie && i + 1 < g2::kMaxSteps && lane[i + 1] == '*') lane[i + 1] = '+';
        }
        else
        {
            if (lane[i] == '-') return;
            lane[i] = '-';
            if (i + 1 < g2::kMaxSteps && lane[i + 1] == '+') lane[i + 1] = '*';
        }
        publish (p);
    }

    // Tie on: runs of steps become single held notes. Off: every step is its own hit.
    void retieLane (int d, bool tie)
    {
        g2::Pattern p;
        { std::lock_guard<std::mutex> lock (mutex); p = uiPattern; }
        char* lane = p.lanes[d];
        for (int i = 0; i < g2::kMaxSteps; ++i)
            if (lane[i] != '-') lane[i] = (tie && i > 0 && lane[i - 1] != '-') ? '+' : '*';
        publish (p);
    }

    // New random notes on one lane: Density sets how full it gets; with Tie, notes are 1-3 steps.
    void randomizeLane (int d)
    {
        g2::Pattern p;
        { std::lock_guard<std::mutex> lock (mutex); p = uiPattern; }
        const int n = std::clamp (getInt (kBeats), 1, 8) * std::clamp (getInt (kStepsPerBeat), 1, 8);
        const float density = get (firstDensity + d) * 0.01f;
        const bool tie = getBool (firstTie + d);
        char* lane = p.lanes[d];
        std::memset (lane, '-', g2::kMaxSteps);
        int i = 0;
        while (i < n)
        {
            if (rnd() < density)
            {
                const int len = tie ? 1 + (int) (rnd() * 3.0f) : 1;
                for (int k = 0; k < len && i + k < n; ++k) lane[i + k] = k == 0 ? '*' : '+';
                i += len + (tie ? 1 : 0);             // keep a gap so held notes stay separate
            }
            else ++i;
        }
        publish (p);
        syncSteps();
    }

    float rnd() { rngState ^= rngState << 13; rngState ^= rngState >> 17; rngState ^= rngState << 5; return (rngState & 0xffffff) / 16777216.0f; }
    const char* keep (const std::string& t) { names.push_back (std::make_unique<std::string> (t)); return names.back()->c_str(); }

    void applyEmpty()
    {
        g2::Pattern p;
        publish (p);
    }

    void publish (const g2::Pattern& p)
    {
        std::lock_guard<std::mutex> lock (mutex);
        uiPattern = p;
        patternBox.write (p);
        patternTick.fetch_add (1, std::memory_order_relaxed);
    }

    // One label's share of a lane: one beat per label for patterns up to 4 beats, two beats
    // above that. '#' note start, '=' held, '_' empty, 'x' = note on a muted lane.
    std::string laneText (int d, int part)
    {
        g2::Pattern p;
        {
            std::lock_guard<std::mutex> lock (mutex);
            p = uiPattern;
        }
        const int beats = getInt (kBeats), per = getInt (kStepsPerBeat);
        const int span = beats <= kLaneParts ? 1 : 2;
        const bool muted = getBool (firstMute + d);
        const char* gap = span == 1 ? (per <= 4 ? "   " : " ") : (per <= 4 ? " " : "");
        std::string s;
        for (int b = part * span; b < part * span + span && b < beats; ++b)
        {
            if (b > part * span) s += "    ";
            for (int k = 0; k < per; ++k)
            {
                const int i = b * per + k;
                if (k > 0) s += gap;
                const char c = i < g2::kMaxSteps ? p.lanes[d][i] : '-';
                s += c == '-' ? '_' : muted ? 'x' : c == '*' ? '#' : '=';
            }
        }
        return s;
    }

    // params
    int slotParam[g2::kDevices][g2::kSlots];
    const gb::Slot* slotDesc[g2::kDevices][g2::kSlots] {};
    int firstMute = 0, firstLane = 0, stepPageParam = 0, playheadParam = 0, firstRnd = 0, firstTie = 0, firstDensity = 0, firstStep = 0;
    uint32_t rngState = 0x9E3779B9u;
    std::atomic<int> holdPlayhead { 0 };
    int lastPlayhead = -1;
    std::vector<std::unique_ptr<std::string>> names;     // keeps id / name strings alive

    // library (files fixed after construction; programs guarded by mutex)
    std::vector<std::string> files, fileNames;
    std::vector<g2::Program> programs;
    int loadedBank = -1, loadedProgram = -1, loadedScene = -1;
    bool applying = false;
    std::mutex mutex;
    g2::Pattern uiPattern;
    PatternBox patternBox;
    std::atomic<int> patternTick { 0 };

    // audio
    gb::Engine engine;
    gb::Settings settings;
    g2::Pattern pattern;
    float outGain = 1.0f;
    int lastLaneKey = -1;
};

MPC_PLUGIN_ENTRY (GlitterBomb)
