# Glitter Bomb by ECHOSCAPE

Glitter Bomb: a lane-sequenced glitch multi-effect that plays Glitch 2 presets (.g2prg / .g2bnk).

![Glitter Bomb](previews/GlitterBomb_LANES_A.png)

| | |
|---|---|
| ![LANES_B](previews/GlitterBomb_LANES_B.png) | ![Modulate](previews/GlitterBomb_Modulate.png) |
| ![TapeStop](previews/GlitterBomb_TapeStop.png) | ![Retrig](previews/GlitterBomb_Retrig.png) |
| ![Reverse](previews/GlitterBomb_Reverse.png) | ![Stretch](previews/GlitterBomb_Stretch.png) |
| ![Lofi](previews/GlitterBomb_Lofi.png) | ![Distort](previews/GlitterBomb_Distort.png) |
| ![Gater](previews/GlitterBomb_Gater.png) | ![Delay](previews/GlitterBomb_Delay.png) |
| ![Shuffle](previews/GlitterBomb_Shuffle.png) | ![Random](previews/GlitterBomb_Random.png) |
| ![PRESET](previews/GlitterBomb_PRESET.png) | ![MUTES](previews/GlitterBomb_MUTES.png) |

## Downloads (version 1.1.0)

- [`ECHOSCAPE-Glitter-Bomb-v1.1.0-MPC-Gen1.zip`](dist/ECHOSCAPE-Glitter-Bomb-v1.1.0-MPC-Gen1.zip): MPC Live, Live II, One, One+, X, X SE, Key 61/37, Force (32-bit)
- [`ECHOSCAPE-Glitter-Bomb-v1.1.0-MPC-Gen2.zip`](dist/ECHOSCAPE-Glitter-Bomb-v1.1.0-MPC-Gen2.zip): MPC Live III, MPC XL and later (64-bit); effects also load on the MPC Sample
- [`ECHOSCAPE-Glitter-Bomb-v1.1.0-Windows-CLAP.zip`](dist/ECHOSCAPE-Glitter-Bomb-v1.1.0-Windows-CLAP.zip): Windows 64-bit CLAP
- [`ECHOSCAPE-Glitter-Bomb-v1.1.0-Windows-VST3.zip`](dist/ECHOSCAPE-Glitter-Bomb-v1.1.0-Windows-VST3.zip): Windows 64-bit VST3

The same zips can be attached to a GitHub release.

## Install on the MPC

Needs MPC OS 3.10.1 or later with External Plugin Support turned on:
Preferences > Enhancements (Beta) > Enable Enhancements and External Plugin Support.

  1. Unzip.
  2. Copy the folder "ECHOSCAPE - VST - Glitter Bomb" into a folder named "VST2 Plugins"
     at the top of your MPC's drive (internal drive, SD card or USB stick). Create the folder if needed.
  3. Restart the MPC, then load Glitter Bomb as an insert effect.

Each zip also has an INSTALL.txt.

## Source

Full MPC Plugin SDK project: `src/` (engine and plugin), `skin/` (skin builder), `skins/` (built skin), `ui.json`, `plugin.json`, plus the original notes in `PLUGIN-NOTES.md`. Build with `python3 tools/build.py "plugins/Glitter Bomb" --target all` from the SDK.

*Screens above are rendered with the MPC Plugin SDK previewer; XY pads and live meters are drawn by the MPC itself.*

---
ECHOSCAPE · [thumpermusic.us](https://www.thumpermusic.us) · [Bandcamp](https://thumper1.bandcamp.com/) · [Ko-fi](https://ko-fi.com/jamiestarrmusic)
