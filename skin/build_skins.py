#!/usr/bin/env python3
"""build_skins.py - builds Glitter Bomb's MPC touch UI into ../skins/.

Layout (function keys along the bottom of the MPC screen, press again for sub-tabs):
  F1 LANES A / LANES B   hand-written step grids: Randomizer, Modulator, Tape Stop, Retrigger,
             Reverser, Stretcher on A; Lofi, Distortion, Gater, Delay, Shuffler on B. Each lane
             has a hold pad (touch and hold to play the effect live), Mute (M), Random (dice,
             momentary) and 16 step buttons. Step Page picks which 16 of up to 64 steps are shown.
  F2 Modulate / TapeStop / Retrig / Reverse      one page per effect, with its lane settings
  F3 Stretch / Lofi / Distort / Gater            (Mute, Tie, Density) on the same page
  F4 Delay / Shuffle / Random
  F5 PRESET + MUTES

The effect pages come from the SDK's gen_ui.py (themed knobs); this script writes the ui.json
for it, then adds the LANES tab, folds the pages into sub-tabs and fixes the Q-Link map.

Usage (after a native build so build/params.json exists):
    python3 skin/build_skins.py --sdk /path/to/mpc-plugin-builder-sdk
build.py then copies skins/ verbatim instead of generating a UI.
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
PROJECT = os.path.dirname(HERE)

DEVICES = ["Randomizer", "Modulator", "Tape Stop", "Retrigger", "Reverser", "Stretcher",
           "Lofi", "Distortion", "Gater", "Delay", "Shuffler"]
SHORT = ["Rnd", "Mod", "Tape", "Retr", "Rev", "Str", "Lofi", "Dist", "Gate", "Dly", "Shuf"]
# one colour per effect, used for its hold pad and lane caption
COLOURS = [(255, 255, 255), (62, 242, 255), (255, 160, 60), (255, 79, 216), (164, 107, 255), (90, 200, 255),
           (182, 255, 59), (255, 70, 90), (255, 220, 70), (70, 255, 170), (255, 120, 200)]

DYNAMIC = {"Bank", "Program", "Scene", "Hold"} | {"Lane %s %d" % (s, k) for s in SHORT for k in range(1, 5)}
REAL_CHOICES = {"Hold", "Tape Mode", "Lofi Mode", "Step Page", "Playhead"}
PAGE_A, PAGE_B = [0, 1, 2, 3, 4, 5], [6, 7, 8, 9, 10]     # plus every "* Timing" and "* Filter"
BIPOLAR = ("Pan", "FM", "Tone", "Spread", "Mod Amt")

TABS = ["Random", "Modulate", "TapeStop", "Retrig", "Reverse", "Stretch", "Lofi", "Distort", "Gater", "Delay", "Shuffle"]
FN = {"LANES A": (0, 0), "LANES B": (0, 1),
      "Modulate": (1, 0), "TapeStop": (1, 1), "Retrig": (1, 2), "Reverse": (1, 3),
      "Stretch": (2, 0), "Lofi": (2, 1), "Distort": (2, 2), "Gater": (2, 3),
      "Delay": (3, 0), "Shuffle": (3, 1), "Random": (3, 2),
      "PRESET": (4, 0), "MUTES": (4, 1)}

# ---------------------------------------------------------------- order-preserving JSON
# The MPC's skin parser reads keys in order and relies on duplicate "version" keys, so the
# files are handled as lists of (key, value) pairs, never as dicts.

class Obj(list):
    pass


def load_pairs(path):
    with open(path, encoding="utf-8") as f:
        return json.load(f, object_pairs_hook=lambda pairs: Obj(pairs))


def dump_pairs(value, indent=0):
    pad = "  " * indent
    if isinstance(value, Obj):
        if not value:
            return "{}"
        items = ["%s  %s: %s" % (pad, json.dumps(k), dump_pairs(v, indent + 1)) for k, v in value]
        return "{\n" + ",\n".join(items) + "\n" + pad + "}"
    if isinstance(value, list):
        if not value:
            return "[]"
        items = ["%s  %s" % (pad, dump_pairs(v, indent + 1)) for v in value]
        return "[\n" + ",\n".join(items) + "\n" + pad + "]"
    return json.dumps(value)


def get(obj, key):
    for k, v in obj:
        if k == key:
            return v
    raise KeyError(key)


def setk(obj, key, value):
    for i, (k, v) in enumerate(obj):
        if k == key:
            obj[i] = (k, value)
            return
    obj.append((key, value))


def O(*pairs):
    return Obj(list(pairs))

# ---------------------------------------------------------------- component helpers

def bounds(x, y, w, h, focus="No", hide=False):
    return O(("version", 1), ("acceptsHWFocus", focus), ("showWhenDataModelInvalid", "Hide" if hide else "Show"),
             ("whenVisible", "Always"), ("boundsType", "Absolute"), ("bounds", "%d %d %d %d" % (x, y, w, h)))


def entry(name, wtype, data, b, remap=None):
    return O(("version", 2),
             ("componentData", O(("version", 1), ("name", name), ("type", wtype), ("data", data))),
             ("handle remapping", O(("version", 1), ("map", [O(("key", k), ("value", v)) for k, v in (remap or [])]))),
             ("bounds", b))


def text_style(height, colour, just="horizontallyCentred verticallyCentred", style="SemiBold", case="Original"):
    return O(("version", 1), ("font", O(("version", 1), ("name", "Titillium Web"), ("style", style), ("height", float(height)))),
             ("colour", colour), ("justification", just), ("case", case))


def label_value(name, handle, x, y, w, h, height=22, colour="fff6eeff", just="horizontallyCentred verticallyCentred"):
    return entry(name, "Label", O(("version", 1), ("textStyle", text_style(height, colour, just)), ("type", "Value"), ("handleName", handle)),
                 bounds(x, y, w, h, hide=True))


def label_text(name, text, x, y, w, h, height=20, colour="ff8f7cab", just="left verticallyCentred"):
    return entry(name, "Label", O(("version", 1), ("textStyle", text_style(height, colour, just, "Regular", "Upper Case")),
                                  ("type", "Text"), ("handleName", "Invalid"), ("text", text)), bounds(x, y, w, h))


def image(name, path, x, y, w, h):
    return entry(name, "Image", O(("version", 2), ("imageType", "Regular"), ("colour", "0"), ("image", path)), bounds(x, y, w, h))

# ---------------------------------------------------------------- images
ROW_Y0, ROW_H = 66, 93           # lane rows on the LANES pages
PAD_W, BTN_W, CELL_H = 150, 52, 80
STEP_X0, STEP_W, STEP_PITCH, BEAT_GAP = 290, 54, 60, 8


def step_x(k):
    return STEP_X0 + k * STEP_PITCH + (k // 4) * BEAT_GAP


def make_images(out):
    from PIL import Image, ImageDraw, ImageFont

    def font(size):
        try:
            return ImageFont.load_default(size=size)
        except TypeError:
            return ImageFont.load_default()

    def gloss(im, r, strength):
        w, h = im.size
        g = Image.new("RGBA", (w, h), (0, 0, 0, 0))
        ImageDraw.Draw(g).rounded_rectangle((5, 4, w - 6, h // 2 - 2), r, fill=(255, 255, 255, strength))
        im.alpha_composite(g)

    dark = (34, 22, 54, 255)
    for d, name in enumerate(DEVICES):
        c = COLOURS[d]
        for on in (False, True):
            # hold pad
            im = Image.new("RGBA", (PAD_W, CELL_H), (0, 0, 0, 0))
            dr = ImageDraw.Draw(im)
            dr.rounded_rectangle((1, 1, PAD_W - 2, CELL_H - 2), 10, fill=c + (255,) if on else dark, outline=c + (255,), width=3)
            gloss(im, 7, 55 if on else 16)
            dr = ImageDraw.Draw(im)
            dr.text((PAD_W // 2, CELL_H // 2 - 8), name.upper(), fill=(10, 6, 20, 255) if on else c + (255,), font=font(19), anchor="mm")
            dr.text((PAD_W // 2, CELL_H // 2 + 16), "HOLD", fill=(10, 6, 20, 200) if on else c + (130,), font=font(13), anchor="mm")
            im.save(os.path.join(out, "hold%02d_%s.png" % (d, "on" if on else "off")))
            # step cells: downbeat cells get a brighter rim when off
            for accent in (False, True):
                im = Image.new("RGBA", (STEP_W, CELL_H), (0, 0, 0, 0))
                dr = ImageDraw.Draw(im)
                if on:
                    dr.rounded_rectangle((2, 2, STEP_W - 3, CELL_H - 3), 7, fill=c + (255,), outline=(255, 255, 255, 200), width=2)
                    gloss(im, 5, 70)
                else:
                    rim = c + ((190,) if accent else (95,))
                    dr.rounded_rectangle((2, 2, STEP_W - 3, CELL_H - 3), 7, fill=(26, 16, 42, 255) if accent else (20, 12, 34, 255), outline=rim, width=2)
                im.save(os.path.join(out, "step%02d_%s%s.png" % (d, "on" if on else "off", "_a" if accent and not on else "")))

    def small(name, text, fill_on, fg_off, w=BTN_W, h=CELL_H, size=22):
        for on in (False, True):
            im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
            dr = ImageDraw.Draw(im)
            dr.rounded_rectangle((1, 1, w - 2, h - 2), 8, fill=fill_on + (255,) if on else dark, outline=(fill_on if on else fg_off) + (255,), width=2)
            if on:
                gloss(im, 5, 60)
            dr = ImageDraw.Draw(im)
            dr.text((w // 2, h // 2), text, fill=(10, 6, 20, 255) if on else fg_off + (255,), font=font(size), anchor="mm")
            im.save(os.path.join(out, "%s_%s.png" % (name, "on" if on else "off")))

    small("mute", "M", (255, 70, 90), (200, 170, 220))
    # dice face for the momentary Random button
    for on in (False, True):
        w, h = BTN_W, CELL_H
        im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
        dr = ImageDraw.Draw(im)
        dr.rounded_rectangle((1, 1, w - 2, h - 2), 8, fill=(62, 242, 255, 255) if on else dark, outline=(62, 242, 255, 255), width=2)
        dot = (10, 6, 20, 255) if on else (62, 242, 255, 255)
        cx, cy = w // 2, h // 2 - 8
        dr.rounded_rectangle((cx - 15, cy - 15, cx + 15, cy + 15), 5, outline=dot, width=2)
        for dx, dy in ((-7, -7), (7, 7), (0, 0), (7, -7), (-7, 7)):
            dr.ellipse((cx + dx - 3, cy + dy - 3, cx + dx + 3, cy + dy + 3), fill=dot)
        dr.text((cx, h - 14), "RND", fill=dot, font=font(12), anchor="mm")
        im.save(os.path.join(out, "rnd_%s.png" % ("on" if on else "off")))
    for i, t in enumerate(["1-16", "17-32", "33-48", "49-64"]):
        small("page%d" % i, t, (255, 79, 216), (255, 160, 230), w=96, h=40, size=18)
    # playhead: a lit bar over the step that is playing
    for on in (False, True):
        im = Image.new("RGBA", (STEP_W, 12), (0, 0, 0, 0))
        ImageDraw.Draw(im).rounded_rectangle((2, 2, STEP_W - 3, 9), 3, fill=(255, 246, 238, 255) if on else (255, 255, 255, 22))
        im.save(os.path.join(out, "ph_%s.png" % ("on" if on else "off")))

    # row strips behind each page's lanes
    for tag, lanes in (("a", PAGE_A), ("b", PAGE_B)):
        w, h = 1272, len(lanes) * ROW_H
        im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
        dr = ImageDraw.Draw(im)
        for r, d in enumerate(lanes):
            y = r * ROW_H
            dr.rounded_rectangle((0, y + 2, w - 1, y + ROW_H - 3), 10, fill=(30, 18, 50, 255), outline=COLOURS[d] + (90,), width=1)
        im.save(os.path.join(out, "lanes_bg_%s.png" % tag))

# ---------------------------------------------------------------- LANES pages

def toggle_btn(name, on, off, handle, x, y, w, h, momentary=False):
    data = O(("version", 2), ("onImage", on), ("offImage", off), ("buttonId", 1), ("numButtonsInGroup", 1),
             ("handleName", ("ResetOnGestureEnd/" + handle) if momentary else handle), ("gestureBehaviour", "Hold" if momentary else "Instant"))
    return entry(name, "Button", data, bounds(x, y, w, h))


def radio_btn(name, on, off, handle, bid, count, x, y, w, h, momentary=False):
    data = O(("version", 2), ("onImage", on), ("offImage", off), ("buttonId", bid), ("numButtonsInGroup", count),
             ("handleName", ("ResetOnGestureEnd/" + handle) if momentary else handle), ("gestureBehaviour", "Hold" if momentary else "Instant"))
    return entry(name, "Button", data, bounds(x, y, w, h))


def lanes_tab(params, tag, lanes, sub):
    by_name = {p["name"]: p["index"] for p in params}
    P = lambda name: "Parameter %d" % by_name[name]
    comps = [
        label_text("program caption", "Program", 14, 4, 100, 40),
        label_value("program", P("Program"), 112, 4, 420, 40, 21, "ffff4fd8", "left verticallyCentred"),
        label_text("scene caption", "Scene", 540, 4, 70, 40),
        label_value("scene", P("Scene"), 606, 4, 230, 40, 19, "ff3ef2ff", "left verticallyCentred"),
        label_text("steps caption", "Steps", 850, 4, 70, 40),
    ]
    for i in range(4):
        comps.append(radio_btn("page %d" % i, "page%d_on.png" % i, "page%d_off.png" % i, P("Step Page"), i, 4, 914 + i * 90, 4, 86, 40))
    for k in range(16):
        comps.append(radio_btn("playhead %d" % k, "ph_on.png", "ph_off.png", P("Playhead"), k + 1, 17, step_x(k), 50, STEP_W, 12))
    comps.append(image("lanes bg", "lanes_bg_%s.png" % tag, 4, ROW_Y0, 1272, len(lanes) * ROW_H))
    for r, d in enumerate(lanes):
        y = ROW_Y0 + r * ROW_H + (ROW_H - CELL_H) // 2
        comps.append(radio_btn("hold %d" % d, "hold%02d_on.png" % d, "hold%02d_off.png" % d, P("Hold"), d + 1, 12,
                               10, y, PAD_W, CELL_H, momentary=True))
        comps.append(toggle_btn("mute %d" % d, "mute_on.png", "mute_off.png", P(SHORT[d] + " Mute"), 10 + PAD_W + 8, y, BTN_W, CELL_H))
        comps.append(toggle_btn("random %d" % d, "rnd_on.png", "rnd_off.png", P(SHORT[d] + " Random"), 10 + PAD_W + 8 + BTN_W + 6, y, BTN_W, CELL_H, momentary=True))
        for k in range(16):
            off = "step%02d_off%s.png" % (d, "_a" if k % 4 == 0 else "")
            comps.append(toggle_btn("step %d.%d" % (d, k), "step%02d_on.png" % d, off, P("%s Step %d" % (SHORT[d], k + 1)), step_x(k), y, STEP_W, CELL_H))
    root = O(("version", 2), ("actions", []),
             ("backgroundData", O(("version", 1), ("focussed", O(("version", 1), ("colour", "ff120a1f"), ("image", ""))),
                                  ("unfocussed", O(("version", 1), ("colour", "ff120a1f"), ("image", ""))))),
             ("ignoreMousePresses", False), ("disableCoarseDataWheel", False), ("componentsData", comps))
    return O(("version", 1), ("tabName", "LANES " + tag.upper()), ("fnKeyIndex", 0), ("fnKeySubIndex", sub),
             ("componentDefinition", root), ("qlinkBoundsData", []))

# ---------------------------------------------------------------- ui.json for gen_ui

def control(p):
    name, kind = p["name"], p["kind"]
    if kind == "bool":
        return {"param": name, "widget": "switch"}
    c = {"param": name, "widget": "knob"}
    if kind == "choice":
        c["overlay"] = "menu"
    elif name.split(" ", 1)[-1] in BIPOLAR or name == "Master Pan":
        c["polarity"] = "bipolar"
    return c


def make_ui(params):
    by = {p["name"]: p for p in params}
    pages = []
    for d in range(1, 11):
        pre = SHORT[d] + " "
        mine = [p for p in params if p["name"].startswith(pre) and not p["name"].endswith(("Mute", "Weight", "Random", "Tie", "Density"))
                and " Step " not in p["name"]]
        lane = [by[pre + "Mute"], by[pre + "Tie"], by[pre + "Density"]]
        pages.append({"name": TABS[d], "controls": [control(p) for p in mine + lane]})
    pages.append({"name": "Random", "controls": [control(by[s + " Weight"]) for s in SHORT[1:]] +
                  [control(by["Rnd " + n]) for n in ("Mute", "Tie", "Density")]})
    preset = ["Bank", "Program", "Scene", "Beats", "Steps/Beat", "Master Mix", "Master Pan", "Master Vol", "Soft Clip", "Output"]
    pages.append({"name": "PRESET", "controls": [control(by[n]) for n in preset] + [{"widget": "text", "text": "ECHOSCAPE"}]})
    pages.append({"name": "MUTES", "controls": [control(by[s + " Mute"]) for s in SHORT]})
    return {"kit": {"theme": "cyan", "accent": "ffff4fd8"}, "qlinkGroups": "rows", "pages": pages,
            "style": {"background": "ff120a1f", "text": "fff6eeff", "muted": "ff8f7cab"}}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sdk", required=True, help="path to the MPC plugin builder SDK")
    ap.add_argument("--basic", action="store_true", help="skip the LANES page (fallback if the MPC rejects it)")
    ap.add_argument("--out", default=os.path.join(PROJECT, "skins"), help="destination folder (default: skins/)")
    args = ap.parse_args()

    params_path = os.path.join(PROJECT, "build", "params.json")
    if not os.path.exists(params_path):
        sys.exit("build/params.json not found: run  python tools/build.py <project> --target native  first")
    data = json.load(open(params_path))
    for p in data["params"]:
        n = p["name"]
        if n in DYNAMIC:
            p["kind"], p["choices"] = "int", []
        elif p["kind"] == "choice" and not (n in REAL_CHOICES or n.endswith(" Timing") or n.endswith(" Filter")):
            p["kind"], p["choices"] = "float", []          # tempo times: their display text is not a fixed list
    params = data["params"]

    tmp = tempfile.mkdtemp()
    patched = os.path.join(tmp, "params.json")
    json.dump(data, open(patched, "w"))
    ui_path = os.path.join(tmp, "ui.json")
    json.dump(make_ui(params), open(ui_path, "w"), indent=1)
    shutil.copy(ui_path, os.path.join(PROJECT, "ui.json"))      # kept for reference / plain gen_ui builds
    out = os.path.join(tmp, "skins")
    subprocess.check_call([sys.executable, os.path.join(args.sdk, "tools", "gen_ui.py"), "--params", patched,
                           "--ui", ui_path, "--out", out, "--kit-cache", os.path.join(tmp, "kit")])

    tui_path, ql_path = os.path.join(out, "TUI.json"), os.path.join(out, "Q-Links.json")
    tui = load_pairs(tui_path)
    tabs = get(get(tui, "pageData"), "tabs")
    names = [get(t, "tabName") for t in tabs]
    if not args.basic:
        tabs.insert(0, lanes_tab(params, "b", PAGE_B, 1))
        tabs.insert(0, lanes_tab(params, "a", PAGE_A, 0))
    for t in tabs:
        key, sub = FN[get(t, "tabName")]
        if args.basic:
            key = max(0, key - 1) if key > 0 else key
        setk(t, "fnKeyIndex", key)
        setk(t, "fnKeySubIndex", sub)
    open(tui_path, "w").write(dump_pairs(tui) + "\n")

    by_name = {p["name"]: p["index"] for p in params}
    ql = load_pairs(ql_path)
    mapping = get(get(ql, "Screen Mode Q-Links"), "map")
    for m in mapping:
        key, sub = FN[names[get(m, "Tab") - 1]]
        if args.basic:
            key = max(0, key - 1) if key > 0 else key
        setk(m, "Tab", key + 1)
        setk(m, "SubTab", sub + 1)
    if not args.basic:
        for sub, lanes in ((2, PAGE_B), (1, PAGE_A)):
            order = ["Program", "Scene", "Step Page", "Master Mix", "Beats", "Steps/Beat", "Master Vol", "Output"] + \
                    [SHORT[d] + " Density" for d in lanes]
            qlinks = O(*[("Q-Link %d" % (i + 1), by_name[order[i]] if i < len(order) else -1) for i in range(16)])
            mapping.insert(0, O(("Tab", 1), ("SubTab", sub), ("Bank Direction", "RowTopDown"), ("Q-Links", qlinks)))
    open(ql_path, "w").write(dump_pairs(ql) + "\n")

    if not args.basic:
        make_images(out)
    dest = os.path.abspath(args.out)
    if os.path.exists(dest):
        shutil.rmtree(dest)
    shutil.copytree(out, dest)
    shutil.rmtree(tmp)
    print("skins written to", dest)


if __name__ == "__main__":
    main()
