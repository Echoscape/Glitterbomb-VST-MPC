// Renders every program / scene of every Glitch 2 preset file given on the command line through
// the engine (4 bars of a drum-ish test loop at 120 BPM) and checks for NaN, silence and peaks.
//   g++ -std=c++17 -O2 -I../src preset_render.cpp -o preset_render && ./preset_render files...
#include <chrono>
#include <cstdio>
#include "../src/GlitchEngine.h"

int main (int argc, char** argv)
{
    const double sr = 44100.0, bpm = 120.0;
    const int block = 256, total = (int) (sr * 8.0);          // 4 bars
    std::vector<float> inL (total), inR (total), outL (block), outR (block);
    for (int i = 0; i < total; ++i)                            // kick on beats + noise hats + a tone
    {
        const double t = i / sr, beat = t * bpm / 60.0;
        const double ph = beat - std::floor (beat), ph8 = beat * 2 - std::floor (beat * 2);
        const float kick = (float) (std::sin (2 * M_PI * 55 * ph * (1 + 2 * std::exp (-ph * 30))) * std::exp (-ph * 8));
        const float hat = (float) ((sp::dsp::lerpf (-1, 1, echo::hash01 (i)) ) * std::exp (-ph8 * 40) * 0.2);
        const float tone = (float) (0.15 * std::sin (2 * M_PI * 220 * t));
        inL[(size_t) i] = 0.6f * kick + hat + tone;
        inR[(size_t) i] = 0.6f * kick - hat + tone;
    }
    double inRms = 0;
    for (float x : inL) inRms += x * x;
    inRms = std::sqrt (inRms / total);

    int files = 0, progs = 0, scenes = 0, bad = 0, silent = 0, loud = 0;
    double worstPeak = 0, renderSec = 0, audioSec = 0;
    gb::Engine engine;
    engine.prepare (sr);
    for (int a = 1; a < argc; ++a)
    {
        auto programs = g2::programsFromFile (argv[a]);
        if (programs.empty()) { std::printf ("UNREADABLE %s\n", argv[a]); ++bad; continue; }
        ++files;
        for (auto& pr : programs)
        {
            ++progs;
            for (size_t si = 0; si < pr.scenes.size() && si < 4; ++si)
            {
                auto& sc = pr.scenes[si];
                ++scenes;
                gb::Settings s;
                std::memcpy (s.v, sc.values, sizeof (s.v));
                s.masterMix = pr.masterMix; s.masterPan = pr.masterPan; s.masterVolume = pr.masterVolume; s.softClip = pr.softClip;
                engine.reset();
                double peak = 0, rms = 0, diff = 0;
                bool nan = false;
                uint32_t seen = 0;
                const auto t0 = std::chrono::steady_clock::now();
                for (int i = 0; i < total; i += block)
                {
                    const int n = std::min (block, total - i);
                    engine.process (&inL[(size_t) i], &inR[(size_t) i], outL.data(), outR.data(), n,
                                    i / sr * bpm / 60.0, true, bpm, s, sc.pattern);
                    seen |= engine.activeMask;
                    for (int k = 0; k < n; ++k)
                    {
                        if (! std::isfinite (outL[(size_t) k]) || ! std::isfinite (outR[(size_t) k])) nan = true;
                        peak = std::max (peak, (double) std::max (std::fabs (outL[(size_t) k]), std::fabs (outR[(size_t) k])));
                        rms += outL[(size_t) k] * outL[(size_t) k];
                        const float dd = outL[(size_t) k] - inL[(size_t) (i + k)]; diff += dd * dd;
                    }
                }
                renderSec += std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
                audioSec += total / sr;
                rms = std::sqrt (rms / total); diff = std::sqrt (diff / total);
                if (std::getenv ("GB_VERBOSE")) std::printf ("  %-30s scene %3d lanes %03x peak %.2f rms %.3f diff %.3f\n", pr.name.substr (0, 30).c_str(), sc.index, seen, peak, rms, diff);
                worstPeak = std::max (worstPeak, peak);
                const bool isSilent = rms < inRms * 0.02, isLoud = peak > 4.0;
                if (nan) ++bad;
                if (isSilent) ++silent;
                if (isLoud) ++loud;
                if (nan || isLoud || (isSilent && argc < 40))
                    std::printf ("%s %-28s scene %d peak %.2f rms %.3f lanes %03x  %s\n", nan ? "NAN " : isLoud ? "LOUD" : "QUIET",
                                 pr.name.substr (0, 28).c_str(), sc.index, peak, rms, seen, argv[a]);
            }
        }
    }
    std::printf ("\n%d files, %d programs, %d scenes rendered | NaN/unreadable %d | quiet %d | peak>4 %d | worst peak %.2f\n",
                 files, progs, scenes, bad, silent, loud, worstPeak);
    std::printf ("CPU: %.1fx realtime on this machine (%.2f%% of one core)\n", audioSec / renderSec, 100.0 * renderSec / audioSec);
    return bad == 0 ? 0 : 1;
}
