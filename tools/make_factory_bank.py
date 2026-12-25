#!/usr/bin/env python3
"""make_factory_bank.py - writes Content/Banks/ECHOSCAPE Factory.g2bnk, Glitter Bomb's own presets,
in Glitch 2's bank format (so the same file also opens in Glitch 2).

Values are normalised 0..1 in Glitch 2's slot layout (see src/Layout.h):
  device block: [0] randomizer weight, [1] mix, [2] pan, [3] volume (0.5 = 100%), [4] filter type
                (0 off, .25 LP, .5 HP, .75 BP, 1 BS), [5] cutoff, [6] resonance, [7..] effect values.
Lanes: '-' empty, '*' note start, '+' held.
"""
import os

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(os.path.dirname(HERE), "Content", "Banks", "ECHOSCAPE Factory.g2bnk")

MOD, TAPE, RETR, REV, STR, LOFI, DIST, GATE, DLY, SHUF = range(1, 11)
EVEN, TRIP, DOT, FREE = 1 / 3, 2 / 3, 1.0, 0.0

# Glitch 2 init values for the effect slots [7..13]
INIT = {
    MOD:  [0.0878, 1.0, 0.0, 0.5, 0.008, 0.0982, 0.5],
    TAPE: [0.5, 0.0, EVEN, 0.0],
    RETR: [EVEN, 0.6667, 0.6667, 0.5, 0.0],
    REV:  [0.5, EVEN, 0.0, 1.0],
    STR:  [0.25, 0.2424, 0.5, 0.5, 0.008, 0.0982, 0.0],
    LOFI: [0.8516, 0.5833, 0.0, 0.5, 0.008, 0.0982],
    DIST: [0.0, 0.2, 0.5, 0.75, 0.0],
    GATE: [0.05, 0.5, EVEN],
    DLY:  [0.3333, EVEN, 0.5, 0.5, 0.5, 0.5, 1.0],
    SHUF: [EVEN, 0.3333, 0.0, 1.0, 0.1429, 0.0, 0.0],
}


def scene(fx=None, lanes=None, beats=4, steps=4, seed=1234, gater=None, weights=None):
    """fx: {device: {slot: value}} overrides; lanes: {device: 'pattern'}"""
    blocks = [[0.5, 1.0, 0.5, 0.5, 0.0, 0.5, 0.2, 0.0, 0.0, 0.0]]
    for d in range(1, 11):
        b = [0.5, 1.0, 0.5, 0.5, 0.0, 0.5, 0.2] + INIT[d] + [0.0] * (13 - len(INIT[d]))
        if weights and d in weights:
            b[0] = weights[d]
        for slot, v in (fx or {}).get(d, {}).items():
            b[slot] = v
        blocks.append(b)
    values = " ".join("%.6g" % v for b in blocks for v in b)
    seq = []
    for d, pat in sorted((lanes or {}).items()):
        pat = pat.replace(" ", "")
        seq.append("        <Sequence%d>%s</Sequence%d>" % (d, (pat + "-" * 64)[:64], d))
    g = gater or [1.0, 0.0] * 8
    return values, beats, steps, seq, seed, g


def program(name, scenes, mix=1.0, vol=0.5, order="0 1 2 3 4 5 6 7 8 9 10", softclip=False):
    return dict(name=name, scenes=scenes, mix=mix, vol=vol, order=order, softclip=softclip)


PROGRAMS = [
    program("Glitter Bomb", [scene(
        fx={RETR: {8: 0.70, 9: 0.30, 10: 0.8}, REV: {7: 0.45}, GATE: {8: 0.5, 7: 0.1}, LOFI: {7: 0.55, 8: 0.45},
            STR: {7: 0.15}},
        lanes={RETR: "---- ---- ---- *+++", REV: "---- *+-- ---- ----", GATE: "---- ---- *+++ ----",
               LOFI: "---- ---- *+++ ----", STR: "---- ---- ---- ----", TAPE: "---- ---- ---- ----"},
        gater=[1, 0, 1, 1, 0, 1, 1, 0, 1, 0, 1, 1, 0, 1, 0.5, 0.25])]),
    program("Sugar Stutter", [scene(
        fx={RETR: {8: 0.67, 9: 0.20, 10: 1.0, 11: 0.2, 5: 0.85, 4: 0.5}},
        lanes={RETR: "---- ---- --*+ *+++"}),
        scene(fx={RETR: {7: TRIP, 8: 0.6, 9: 0.6, 10: 0.0}},
              lanes={RETR: "--*+ --*+ --*+ *+++"}, seed=77)]),
    program("Slush Stop", [scene(
        fx={TAPE: {7: 0.75, 8: 0.6, 10: 0.0}, DLY: {7: 0.5, 8: DOT, 11: 0.5, 12: 0.55, 13: 0.6}, STR: {7: 0.1, 8: 0.4}},
        lanes={TAPE: "---- ---- ---- ---- ---- ---- *+++ ++++", DLY: "---- ---- ---- *--- ---- ---- ---- *---",
               STR: "---- ---- *+++ ---- ---- ---- ---- ----"}, beats=8, steps=4)], mix=1.0),
    program("Bubblegum Gate", [scene(
        fx={GATE: {7: 0.15, 8: 0.5}, MOD: {7: 0.35, 8: 0.6, 13: 0.4}, DLY: {7: 0.33, 8: TRIP, 11: 0.35, 12: 0.4, 13: 0.5}},
        lanes={GATE: "*+++ ++++ ++++ ++++", MOD: "---- ---- *+++ ----", DLY: "---* ---- ---* ----"},
        gater=[1, 0.6, 0, 1, 0, 0.8, 1, 0, 1, 0.5, 0, 1, 1, 0, 0.7, 0.3])]),
    program("Crush Pop", [scene(
        fx={LOFI: {7: 0.35, 8: 0.25, 9: 1.0, 10: 0.7, 11: 0.05, 12: 0.4},
            DIST: {7: 0.35, 8: 0.55, 9: 0.65, 10: 0.8, 11: 0.2, 3: 0.32}},
        lanes={LOFI: "--*+ ---- --*+ ----", DIST: "---- *+-- ---- *+*+"})]),
    program("Reverse Kiss", [scene(
        fx={REV: {7: 0.6, 9: 0.1, 10: 1.0}, DLY: {7: 0.66, 8: EVEN, 11: 0.4, 12: 0.5, 13: 0.5, 10: 0.8}},
        lanes={REV: "---- ---- *+++ ++++", DLY: "---- ---- ---- ---*"})]),
    program("Tape Melt", [scene(
        fx={TAPE: {7: 0.85, 8: 0.85, 10: 0.0}, MOD: {7: 0.05, 8: 0.3, 10: 0.3}, LOFI: {7: 0.6, 8: 0.6}},
        lanes={TAPE: "---- ---- *+++ ++++", MOD: "*+++ ++++ ---- ----", LOFI: "*+++ ++++ ++++ ++++"})]),
    program("Chaos Candy", [scene(
        lanes={0: "*+*+ *+*- *+++ *+*+"},
        weights={MOD: 0.4, TAPE: 0.5, RETR: 1.0, REV: 0.8, STR: 0.6, LOFI: 0.5, DIST: 0.4, GATE: 0.6, DLY: 0.2, SHUF: 0.9},
        fx={SHUF: {8: 0.5, 9: 0.2, 10: 0.5, 11: 0.6, 12: 0.3, 13: 0.3}, RETR: {8: 0.75, 9: 0.4, 10: 1.0}},
        seed=90210)]),
    program("Shuffle Pop", [scene(
        fx={SHUF: {8: 0.6, 9: 0.3, 10: 0.5, 11: 0.7, 12: 0.25, 13: 0.2}},
        lanes={SHUF: "*+++ ++++ ++++ ++++"}, seed=4242),
        scene(fx={SHUF: {8: 0.7, 9: 0.5, 10: 0.25, 11: 0.9, 12: 0.5, 13: 0.5}},
              lanes={SHUF: "*+++ ++++ ++++ ++++", RETR: "---- ---- ---- --*+"}, seed=31337)]),
    program("Ring Sparkle", [scene(
        fx={MOD: {7: 0.6, 8: 1.0, 9: 0.05, 10: 0.75, 11: 0.1, 12: 0.5, 13: 0.8, 4: 0.5, 5: 0.35}},
        lanes={MOD: "--*+ --*+ --*+ --*+"})]),
]


def write():
    lines = ['<?xml version="1.0" encoding="UTF-8"?>', '<GlitchDocument doc_version="3">',
             "  <ActiveProgramIndex>0</ActiveProgramIndex>"]
    for i, p in enumerate(PROGRAMS):
        lines += ["  <Program%d>" % i, "    <Name>%s</Name>" % p["name"], "    <QuantizeFactor>1</QuantizeFactor>",
                  "    <TriggerMode>0</TriggerMode>", "    <MasterMix>%g</MasterMix>" % p["mix"],
                  "    <MasterPanning>0.5</MasterPanning>", "    <MasterVolume>%g</MasterVolume>" % p["vol"],
                  "    <DeviceOrder>%s</DeviceOrder>" % p["order"], "    <ActiveSceneIndex>0</ActiveSceneIndex>",
                  "    <SoftClip>%s</SoftClip>" % ("true" if p["softclip"] else "false")]
        for si, (values, beats, steps, seq, seed, g) in enumerate(p["scenes"]):
            lines += ["    <Scene%d>" % si, "      <ParameterValues>%s</ParameterValues>" % values, "      <Sequencer>",
                      "        <NumBeats>%d</NumBeats>" % beats, "        <NumStepsPerBeat>%d</NumStepsPerBeat>" % steps,
                      "        <LoopEnabled>true</LoopEnabled>"] + seq + ["      </Sequencer>",
                      "      <Seed>%d</Seed>" % seed, "      <GaterVolumeSteps>%s</GaterVolumeSteps>" % " ".join("%g" % v for v in g),
                      "    </Scene%d>" % si]
        lines.append("  </Program%d>" % i)
    lines.append("</GlitchDocument>")
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    print("wrote", OUT, "(%d programs)" % len(PROGRAMS))


if __name__ == "__main__":
    write()
