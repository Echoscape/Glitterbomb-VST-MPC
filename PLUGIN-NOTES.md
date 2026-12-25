# Glitter Bomb — ECHOSCAPE

A lane-sequenced glitch multi-effect for the Akai MPC (Live III, Key 61, X and others) that **reads Glitch 2 presets** (`.g2prg` programs and `.g2bnk` banks) and plays them in sync with the MPC's transport.

It runs ten glitch effects plus the Randomizer, each on its own sequencer lane. Each effect has its own filter, mix, pan and volume, and they run in the preset's device order:

| Lane | What it does |
|---|---|
| Randomizer | Each note picks one of the other effects at random, weighted by that effect's **Weight** |
| Modulator | Ring / amplitude modulator with an oscillator blend, stereo spread and an FM envelope |
| Tape Stop | Slows down and/or speeds up: Stop/Start, Stop, Start/Stop, Start |
| Retrigger | Repeats a slice. The slice length glides from Start Spd to End Spd, with optional decay |
| Reverser | Plays the previous chunk backwards between Point A and Point B |
| Stretcher | Granular slow-down with grain size, smoothing, jitter and a speed envelope |
| Lofi | Sample-rate and bit reduction (signed / unsigned) with an FM envelope on the rate |
| Distortion | Morphs Razor › Shape › Fold › Shift, with drive, tilt tone, and wet/dry |
| Gater | 16-step volume gate (the steps come from the preset) |
| Delay | Synced/free stereo delay. Its send is gated by the lane and the tail rings on after the note |
| Shuffler | Seeded random slice jumps, repeats and reverses |

## Getting your Glitch 2 presets onto the MPC

1. On the MPC's drive (internal storage, SD card or USB), make a folder called **`Glitch 2 Presets`** at the top level, next to `VST2 Plugins`. `Glitch2 Presets` also works.
2. Copy your `.g2prg` / `.g2bnk` files into it. Sub-folders are fine (up to 4 levels deep). macOS `._` files and `__MACOSX` folders are skipped.
3. Load Glitter Bomb as an insert. Up to 2048 files show up in alphabetical order after the factory bank, which ships inside the plugin at `Content/Banks/ECHOSCAPE Factory.g2bnk`.

The presets in your archive are third-party (Supremeja, WaveShaper/Sink, Illformed, Alex Shore and others). Keep them for your own use and don't bundle them if you share the plugin. The factory bank was written for this plugin and is yours to ship.

## Using it

* **Bank / Program / Scene** (PRESET page; Program and Scene are also Q-Links 1–2 on the LANES pages): Bank is a file and Program is a program inside it (a `.g2prg` has one). Scene picks one of the program's scenes. In Glitch these are tied to MIDI notes, but MPC effects get no MIDI, so here you pick them with a knob. Turning a knob loads the preset into all the effect knobs. Tweak whatever you like after that: projects save your tweaks, not the file's values.
* **Press Play.** The lanes lock to the MPC's bar grid. Beats (1–8) × Steps/Beat (1–8) sets the pattern length, just like Glitch.
* **LANES A / LANES B (F1, press again to flip).** Six lanes on A (Randomizer, Modulator, Tape Stop, Retrigger, Reverser, Stretcher) and five on B (Lofi, Distortion, Gater, Delay, Shuffler), so each lane gets a full row. Every row has:
  * a **hold pad** with the effect's name. Touch and hold it to play that effect live, even with the transport stopped. Holding RANDOMIZER plays a random weighted effect.
  * **M**, which mutes the lane (lit red when muted).
  * **RND** (dice), which writes a new random pattern on that lane each time you press it. How full it gets is set by the lane's **Density**.
  * **16 step buttons.** Tap a step to mark it, so the effect hits there. Tap it again to clear it. The white bar above the steps shows the playhead while the MPC is playing.
* **Steps 1-16 / 17-32 / 33-48 / 49-64** (top right of the LANES pages) choose which 16 steps the buttons show. Patterns can be up to 64 steps long (Beats × Steps/Beat on the PRESET page). Steps past the end of the pattern can be marked but don't play.
* **Tie** (on each effect's page): when it's on, marked steps that sit next to each other play as one held note. That's how Tape Stop, Stretcher and Delay usually work. When it's off, every marked step is its own hit, which suits Retrigger and Shuffler. Loading a preset sets Tie to match it, and the preset's exact notes stay as they are until you edit that lane.
* **One page per effect** (F2 Modulate / TapeStop / Retrig / Reverse, F3 Stretch / Lofi / Distort / Gater, F4 Delay / Shuffle / Random). Each page has all of that effect's controls plus its lane settings: Mute, Tie and Density. The Random page holds the Randomizer's weights. Time knobs show note values (1/16, 1/8T, 1/4D…), or milliseconds when Timing is Free.
* **Q-Links on the LANES pages:** Program, Scene, Step Page, Master Mix, Beats, Steps/Beat, Master Vol and Output, then the Density of each lane on that page.
* **MUTES (F5, second sub-tab)** shows all eleven mutes together.
* Your edited patterns are saved with the project.

## How the presets are read (accuracy notes)

Glitch 2 stores every control as a 0–1 value. A scene is 10 values for the Randomizer, then 20 per effect. Older files have 10 effects; newer ones add the Shuffler. Glitter Bomb keeps those values exactly, so a preset lands on the knobs 1:1, but **the file format isn't documented**, so a few things were worked out by reverse engineering and are best guesses:

* Slot order inside each effect comes from the Glitch 2 user guide plus the statistics of 3,200 scenes: which values sit on 4- or 5-step grids, defaults, and single-effect banks.
* Value-to-sound ranges (Hz, ms, note lengths, drive) are my own choices, tuned to sound right. They are not Illformed's exact curves.
* Distortion's Mode is stored as a continuous value, so here it morphs between the four modes.
* A few slots with unknown meaning are read but ignored: Randomizer slots 7–9, Retrigger slot 12, Gater slot 10.
* Not supported: Glitch's Gate/Latch trigger modes (MPC effects get no MIDI), QuantizeFactor, and patterns that don't loop. Every pattern loops with the transport.

If a preset sounds off compared to Glitch 2 on your computer, tell me which effect it is and I can retune that mapping (`src/Layout.h` has all of them in one place).

## Building

Same flow as the other ECHOSCAPE plugins (Akai MPC Plugin SDK):

```bash
cd mpc-plugin-builder-sdk
python3 tools/build.py "path/to/Glitter Bomb" --target native --toolchain gcc   # once: writes build/params.json
python3 "path/to/Glitter Bomb/skin/build_skins.py" --sdk .                      # writes skins/
python3 tools/build.py "path/to/Glitter Bomb"                                   # full build (zig): arm32 + arm64 + output folder
```

Copy the output folder **`ECHOSCAPE - VST - Glitter Bomb`** into `VST2 Plugins` on the MPC drive. If the MPC rejects the custom LANES pages, rebuild the skins with `--basic` to get the generated pages only.

### Files

* `src/GlitterBomb.cpp`: the plugin (parameters, preset loading, lane labels, state)
* `src/GlitchEngine.h`: the sequencer and the ten effects (realtime-safe)
* `src/G2Preset.h`: the `.g2prg` / `.g2bnk` reader
* `src/Layout.h`: which Glitch 2 value goes to which knob, and the value ranges
* `skin/build_skins.py`: the MPC touch UI (LANES A/B step grids, one page per effect, Q-Links)
* `tools/make_factory_bank.py`: regenerates the factory bank (Glitch 2 format)
* `tests/preset_render.cpp`: renders every program/scene of a folder of presets and checks for NaN, silence and overloads

```bash
g++ -std=c++17 -O2 -Isrc tests/preset_render.cpp -o preset_render
find "/path/to/Glitch 2 Presets" -name "*.g2*" -print0 | xargs -0 ./preset_render
```

## Tested here

* All 252 preset files in your archive: 3,097 programs and 3,217 scenes render with no NaN, no silent output and no overloads. All ten effects produce audible changes on the single-effect banks.
* host_sim (the SDK's MPC host simulator) passes with the factory bank and with your full library loaded: state round-trip, parameter sweeps, block sizes 32/128/512, and in-place processing. The only warning is "re-saved chunk differs", which is the saved pattern data.
* The skin validator is clean. Its only complaints were the missing ARM binaries and the output-folder name, and the full build fixes both.
* CPU is about 0.5% of one desktop core. Please check the load on the MPC with a busy preset.
* **Not tested on hardware yet:** the hold pads (momentary buttons) and how often the MPC redraws the lane labels.
