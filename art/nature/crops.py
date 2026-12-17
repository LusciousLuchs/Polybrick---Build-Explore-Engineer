"""Crop models for PolyBrick's farming: the growth stages of every crop in data/survival/crops.json, which also
stand in for the wild plants of data/world/features.json.

Imported by build_nature.py, which hands over its helpers (Geo, leaf, blades, spray, Free, C, box, ...) through
models(ns). A crop model fills one plot, 2 x 2 studs (0.6 m square), centred on the origin: a few plants spread
over it, so a field of plots reads as rows. Every group is free-form (leaves, stalks, heads), with three levels of
detail: the near one in full, the middle one with fewer, broader pieces, and the far one just two crossed sheets in
the group's colour, so a distant field is still a carpet of the right colour and height.

Stage 0 is shared by every crop (sprouts), stage 1 by crops of a kind (grain, maize, leafy, bush), stages 2 and 3
are each crop's own. Produce that shows (cobs, roots, bulbs, heads, pods, flowers) is a second group so the game can
colour it on its own.
"""
import math
import random
import zlib


def models(ns):
    Geo, leaf, blades, spray, Free, C, box = (ns[k] for k in ("Geo", "leaf", "blades", "spray", "Free", "C", "box"))
    CELL, PLATE = ns["CELL"], ns["PLATE"]
    BROAD, SMALL, BIG, BLADE = ns["BROAD"], ns["SMALL"], ns["BIG"], ns["BLADE"]
    Vector, Matrix = ns["Vector"], ns["Matrix"]
    UP = Vector((0, 1, 0))

    # ------------------------------------------------------------ plant spots on the plot
    # Positions in metres from the plot's centre; a little jitter so rows don't look stamped.
    def spots(layout, rng, jitter=0.03):
        pts = {
            "9": [(x, z) for x in (-0.2, 0, 0.2) for z in (-0.2, 0, 0.2)],
            "6": [(x, z) for x in (-0.15, 0.15) for z in (-0.2, 0, 0.2)],
            "5": [(-0.17, -0.17), (0.17, -0.17), (-0.17, 0.17), (0.17, 0.17), (0, 0)],
            "4": [(x, z) for x in (-0.15, 0.15) for z in (-0.15, 0.15)],
            "2": [(-0.15, 0), (0.15, 0)],
            "1": [(0, 0)],
        }[layout]
        return [Vector((x + rng.uniform(-jitter, jitter), 0, z + rng.uniform(-jitter, jitter))) for (x, z) in pts]

    def cross(g, height, width=0.5, shade=(0.45, 0.95), lift=0.0):
        """Two crossed sheets: a crop seen from far away."""
        for (ax, az) in ((1, 0), (0, 1)):
            a = Vector((ax * width / 2, lift, az * width / 2))
            g.sheet([[-a, a], [-a + UP * height, a + UP * height]], [[shade[0]] * 2, [shade[1]] * 2], smooth=False)
        return g

    def stalk(g, root, height, width=0.016, lean=None, shade=(0.55, 0.85), rng=None):
        """A straight (or slightly leaning) stem: a narrow double-sided strip that catches the light from any side."""
        d = UP.copy()
        if lean is not None and rng is not None:
            a = rng.uniform(0, 2 * math.pi)
            d = (UP + Vector((math.cos(a), 0, math.sin(a))) * lean).normalized()
        leaf(g, root, d, Vector((1, 0, 0.3)), height, width, (1.0, 1.0), 0.0, 0.0, shade, False)
        return root + d * height

    def tube(g, base, height, r, segs=4, shade=(0.5, 0.8), taper=0.7):
        prof = [(height, r * taper, shade[1]), (0.0, r, shade[0])]
        g.lathe(base, prof, segs, smooth=True)

    def cells_for(h):
        return box(-1, 0, -1, 2, max(1, int(round(h / PLATE))), 2)

    def free(build, far_shade=0.7):
        return Free(build, far_shade, far=True)

    # ------------------------------------------------------------ sprouts (stage 0 of every crop)
    def sprouts(detail):
        rng = random.Random(901 + detail)
        g = Geo()
        if detail == 2:
            return cross(g, 0.08, 0.45, (0.6, 1.0))
        for p in spots("9", rng):
            blades(g, rng, p, 3 if detail == 0 else 1, 0.09, 0.028, detail, lean=(0.2, 0.6), bend=(0.1, 0.4),
                   shade=(0.6, 1.0))
        return g

    # ------------------------------------------------------------ grains: wheat, barley, rye
    def grain_head(g, top, kind, detail, ripe, rng):
        """An ear on top of a stalk; barley wears long awns, rye a slimmer, longer ear that nods."""
        segs = 5 if detail == 0 else 3
        if kind == "rye":
            h, r = 0.085, 0.012
        elif kind == "barley":
            h, r = 0.06, 0.015
        else:
            h, r = 0.065, 0.017
        base = top - UP * 0.01
        if ripe and kind == "rye":
            base = base + Vector((rng.uniform(-0.02, 0.02), -0.01, rng.uniform(-0.02, 0.02)))   # nodding over
        s1 = 1.0 if ripe else 0.85
        prof = [(h, 0.0, s1), (h * 0.8, r * 0.8, s1), (h * 0.35, r, s1 * 0.9), (0.0, r * 0.6, 0.75)]
        g.lathe(base, prof, segs, rng=rng, rough=0.1, smooth=True)
        if detail == 0:
            n = 5 if kind == "barley" else 3
            ln = 0.075 if kind == "barley" else 0.035
            for k in range(n):
                a = 2 * math.pi * k / n + rng.uniform(-0.3, 0.3)
                out = Vector((math.cos(a), 0, math.sin(a)))
                d = (UP * (1.0 if kind == "barley" else 1.4) + out * 0.5).normalized()
                leaf(g, base + UP * (h * 0.75) + out * r * 0.6, d, out, ln, 0.004, (1.0, 1.0), 0.0, 0.0,
                     (s1 * 0.9, s1), False)

    def grain(kind, stage):
        def build(detail):
            rng = random.Random(zlib.crc32(f"{kind}/{stage}".encode()) % 10000 + detail)  # stable across runs
            g = Geo()
            tall = {1: 0.22, 2: 0.42, 3: 0.55}[stage]
            if detail == 2:
                return cross(g, tall * 0.95, 0.5, (0.5, 1.0))
            n_blades = (4, 2)[detail] if stage > 1 else (4, 2)[detail]
            for p in spots("5", rng, 0.04):
                blades(g, rng, p, n_blades, tall * (0.8 if stage > 1 else 1.0), 0.03, detail,
                       lean=(0.1, 0.45), bend=(0.3, 0.8), shade=(0.45, 0.95))
                if stage >= 2:
                    for k in range(2 if detail == 0 else 1):
                        root = p + Vector((rng.uniform(-0.03, 0.03), 0, rng.uniform(-0.03, 0.03)))
                        top = stalk(g, root, tall * rng.uniform(0.92, 1.05), 0.014, 0.12, (0.55, 0.9), rng)
                        grain_head(g, top, kind, detail, stage == 3, rng)
            return g
        return build

    # ------------------------------------------------------------ maize
    def maize_plant(g, root, height, n_leaves, detail, rng, tassel):
        lean = Vector((rng.uniform(-0.06, 0.06), 1, rng.uniform(-0.06, 0.06))).normalized()
        segs = 5 if detail == 0 else 3
        tube(g, root, height, 0.022, segs, (0.5, 0.8), 0.6)
        a0 = rng.uniform(0, 2 * math.pi)
        for i in range(n_leaves):
            t = (i + 1) / (n_leaves + 1)
            at = root + lean * (height * t)
            a = a0 + math.pi * i + rng.uniform(-0.4, 0.4)
            out = Vector((math.cos(a), 0, math.sin(a)))
            d = (UP * 0.9 + out * 0.8).normalized()
            ln = height * (0.5 if t < 0.6 else 0.4) * rng.uniform(0.85, 1.1)
            leaf(g, at + out * 0.02, d, UP, ln, 0.07 * (1 if detail == 0 else 1.4), BLADE if detail == 0 else (1.0, 0.7, 0.0),
                 rng.uniform(1.0, 1.5), 0.3, (0.5 + 0.1 * t, 1.0), detail == 0)
        if tassel and detail == 0:
            top = root + lean * height
            for k in range(3):
                a = a0 + 2 * math.pi * k / 3
                d = (UP * 2 + Vector((math.cos(a), 0, math.sin(a))) * 0.5).normalized()
                leaf(g, top, d, UP, 0.16, 0.008, (1.0, 1.0), 0.6, 0.0, (0.8, 1.0), False)
        return lean

    def maize(stage):
        def build(detail):
            rng = random.Random(1200 + stage * 10 + detail)
            g = Geo()
            height = {1: 0.3, 2: 1.05, 3: 1.5}[stage]
            if detail == 2:
                return cross(g, height * 0.95, 0.5, (0.45, 0.9))
            for p in spots("4", rng, 0.03):
                maize_plant(g, p, height * rng.uniform(0.9, 1.05), (3, 2)[detail] if stage == 1 else (6, 3)[detail],
                            detail, rng, stage == 3)
            return g
        return build

    def maize_cobs(detail):
        rng = random.Random(1233 + detail)
        g = Geo()
        if detail == 2:
            return g
        for p in spots("4", rng, 0.03):
            lean = Vector((rng.uniform(-0.06, 0.06), 1, rng.uniform(-0.06, 0.06))).normalized()
            for k in range(2 if detail == 0 else 1):
                a = rng.uniform(0, 2 * math.pi)
                out = Vector((math.cos(a), 0, math.sin(a)))
                at = p + lean * rng.uniform(0.65, 0.9) + out * 0.025
                # An ear held at an angle against the stalk: a lathe, then tipped over.
                e = Geo()
                prof = [(0.14, 0.0, 1.0), (0.12, 0.02, 1.0), (0.05, 0.03, 0.9), (0.0, 0.02, 0.7)]
                e.lathe(Vector((0, 0, 0)), prof, 5 if detail == 0 else 4, smooth=True)
                rot = Matrix.Rotation(0.5, 3, UP.cross(out))
                for (q, s) in e.v:
                    g.v.append((at + rot @ q, s))
                base = len(g.v) - len(e.v)
                g.f.extend((tuple(i + base for i in idx), sm) for idx, sm in e.f)
        return g

    # ------------------------------------------------------------ leafy crops: carrots, potatoes, onions, cabbages
    def rosette(g, root, n, length, width, profile, rng, detail, lift=0.6, bend=-0.3, fold=0.3, shade=(0.5, 1.0)):
        a0 = rng.uniform(0, 2 * math.pi)
        for k in range(n):
            a = a0 + 2 * math.pi * k / n + rng.uniform(-0.2, 0.2)
            out = Vector((math.cos(a), 0, math.sin(a)))
            d = (out + UP * lift).normalized()
            leaf(g, root + out * 0.015, d, UP, length * rng.uniform(0.85, 1.15), width, profile,
                 bend * rng.uniform(0.7, 1.3), fold, shade, detail == 0)

    def leafy_young(detail):
        rng = random.Random(1400 + detail)
        g = Geo()
        if detail == 2:
            return cross(g, 0.13, 0.45, (0.55, 1.0))
        for p in spots("5", rng):
            rosette(g, p, (5, 3)[detail], 0.11, 0.05 if detail == 0 else 0.08, SMALL, rng, detail, lift=0.8, bend=-0.4)
        return g

    def carrot(stage):
        def build(detail):
            rng = random.Random(1500 + stage * 10 + detail)
            g = Geo()
            h = (0.27, 0.36)[stage - 2]
            if detail == 2:
                return cross(g, h, 0.5, (0.45, 0.95))
            for p in spots("6", rng, 0.025):
                # Feathery tops: many narrow blades fanning out.
                blades(g, rng, p, (7, 3)[detail], h, 0.03, detail, lean=(0.15, 0.6), bend=(0.4, 1.0), shade=(0.4, 1.0))
            return g
        return build

    def carrot_roots(detail):
        rng = random.Random(1533 + detail)
        g = Geo()
        if detail == 2:
            return g
        for p in spots("6", rng, 0.025):
            prof = [(0.035, 0.0, 1.0), (0.03, 0.022, 1.0), (0.0, 0.026, 0.8), (-0.02, 0.02, 0.6)]
            g.lathe(p + UP * 0.005, prof, 6 if detail == 0 else 4, rng=rng, rough=0.08)
        return g

    def bushy_plant(g, root, height, tiers, n, length, width, detail, rng, stem_lean=0.15, droop=0.4,
                    profile=None, shade=(0.45, 1.0), spread=1.0):
        profile = profile or BROAD
        top = stalk(g, root, height, 0.014, stem_lean, (0.5, 0.75), rng)
        d = (top - root).normalized()
        for i in range(tiers):
            t = (i + 1) / tiers
            hub = root + d * (height * t * 0.95)
            a = rng.uniform(0, 2 * math.pi)
            heading = Vector((math.cos(a), 0, math.sin(a)))
            spray(g, hub, UP, heading, rng, n=n, length=length * (1.1 - 0.3 * t), width=width, spread=spread,
                  bend=droop, lift=0.35 - 0.2 * t, shade=(shade[0] + 0.15 * t, shade[1]),
                  profile=profile if detail == 0 else SMALL, crease=detail == 0, fold=0.25)
        return top

    def potato(stage):
        def build(detail):
            rng = random.Random(1600 + stage * 10 + detail)
            g = Geo()
            h = (0.42, 0.6)[stage - 2]
            if detail == 2:
                return cross(g, h * 0.9, 0.55, (0.4, 0.9))
            for p in spots("6", rng, 0.03):
                bushy_plant(g, p, h * rng.uniform(0.85, 1.05), (4, 2)[detail], 3, 0.14, 0.085, detail, rng,
                            stem_lean=0.3, droop=0.55)
            return g
        return build

    def potato_flowers(detail):
        rng = random.Random(1633 + detail)
        g = Geo()
        if detail == 2:
            return g
        for p in spots("6", rng, 0.03):
            for k in range(2 if detail == 0 else 1):
                at = p + Vector((rng.uniform(-0.06, 0.06), 0.52 * rng.uniform(0.95, 1.08), rng.uniform(-0.06, 0.06)))
                prof = [(0.012, 0.0, 1.0), (0.006, 0.03, 1.0), (0.0, 0.012, 0.8), (-0.01, 0.0, 0.7)]
                g.lathe(at, prof, 5, smooth=False)
        return g

    def onion(stage):
        def build(detail):
            rng = random.Random(1700 + stage * 10 + detail)
            g = Geo()
            h = (0.28, 0.36)[stage - 2]
            if detail == 2:
                return cross(g, h, 0.45, (0.5, 1.0))
            for p in spots("6", rng, 0.02):
                n = (5, 2)[detail]
                # Hollow upright spikes; the ripe crop's tops flop over.
                blades(g, rng, p, n, h, 0.026 if detail == 0 else 0.04, detail, lean=(0.03, 0.2),
                       bend=(0.1, 0.4) if stage == 2 else (0.3, 1.3), shade=(0.5, 1.0))
            return g
        return build

    def onion_bulbs(detail):
        rng = random.Random(1733 + detail)
        g = Geo()
        if detail == 2:
            return g
        for p in spots("6", rng, 0.02):
            r = 0.04 * rng.uniform(0.9, 1.1)
            prof = [(r * 1.1, 0.0, 1.0), (r * 0.8, r * 0.75, 1.0), (r * 0.2, r, 0.85), (-r * 0.3, r * 0.9, 0.65)]
            g.lathe(p + UP * 0.012, prof, 6 if detail == 0 else 4, rng=rng, rough=0.05)
        return g

    def cabbage(stage):
        def build(detail):
            rng = random.Random(1800 + stage * 10 + detail)
            g = Geo()
            h = (0.26, 0.34)[stage - 2]
            if detail == 2:
                return cross(g, h * 0.8, 0.55, (0.45, 0.95))
            for p in spots("4", rng, 0.02):
                n = (7, 4)[detail]
                rosette(g, p, n, 0.17 if stage == 2 else 0.21, 0.12 if detail == 0 else 0.16, BIG if detail == 0 else SMALL,
                        rng, detail, lift=0.55 if stage == 2 else 0.45, bend=-0.5, fold=0.45, shade=(0.4, 1.0))
                if stage == 2 and detail == 0:
                    rosette(g, p + UP * 0.02, 4, 0.1, 0.08, SMALL, rng, detail, lift=1.6, bend=-0.6, fold=0.5,
                            shade=(0.6, 1.0))
            return g
        return build

    def cabbage_head(detail):
        rng = random.Random(1833 + detail)
        g = Geo()
        if detail == 2:
            return g
        for p in spots("4", rng, 0.02):
            r = 0.085 * rng.uniform(0.92, 1.08)
            g.ellipsoid(p + UP * (r * 0.95), Vector((r, r * 0.9, r)), 4 if detail == 0 else 3, 7 if detail == 0 else 5,
                        lambda y: 0.6 + 0.4 * (y * 0.5 + 0.5), rng, 0.08, smooth=True)
        return g

    # ------------------------------------------------------------ bushes: beans, soybeans, peanuts
    def bush_young(detail):
        rng = random.Random(1900 + detail)
        g = Geo()
        if detail == 2:
            return cross(g, 0.22, 0.45, (0.5, 1.0))
        for p in spots("4", rng, 0.03):
            bushy_plant(g, p, 0.15, (2, 1)[detail], 3, 0.09, 0.06, detail, rng, stem_lean=0.2, droop=0.3,
                        profile=SMALL)
        return g

    def beans(stage):
        def build(detail):
            rng = random.Random(2000 + stage * 10 + detail)
            g = Geo()
            h = (0.42, 0.55)[stage - 2]
            if detail == 2:
                return cross(g, h * 0.9, 0.5, (0.4, 0.9))
            for p in spots("6", rng, 0.03):
                bushy_plant(g, p, h * rng.uniform(0.85, 1.05), (3, 2)[detail], 3, 0.13, 0.085, detail, rng,
                            stem_lean=0.15, droop=0.5)
            return g
        return build

    def pods(seed, count, length, r, hang=1.0, hmin=0.3, hmax=0.6):
        def build(detail):
            rng = random.Random(seed + detail)
            g = Geo()
            if detail == 2:
                return g
            for p in spots("6", rng, 0.03):
                for k in range(count if detail == 0 else max(1, count // 2)):
                    a = rng.uniform(0, 2 * math.pi)
                    out = Vector((math.cos(a), 0, math.sin(a)))
                    at = p + UP * rng.uniform(hmin, hmax) + out * rng.uniform(0.03, 0.08)
                    d = (-UP * hang + out * 0.4 + Vector((rng.uniform(-0.3, 0.3), 0, rng.uniform(-0.3, 0.3)))).normalized()
                    # A pod: a slim lathe along d.
                    e = Geo()
                    prof = [(length, 0.0, 0.8), (length * 0.85, r * 0.8, 0.9), (length * 0.3, r, 1.0), (0.0, r * 0.6, 0.9)]
                    e.lathe(Vector((0, 0, 0)), prof, 4, smooth=True)
                    rot = UP.rotation_difference(d).to_matrix()
                    base = len(g.v)
                    g.v.extend((at + rot @ q, s) for (q, s) in e.v)
                    g.f.extend((tuple(i + base for i in idx), sm) for idx, sm in e.f)
            return g
        return build

    def soybeans(stage):
        def build(detail):
            rng = random.Random(2100 + stage * 10 + detail)
            g = Geo()
            h = (0.36, 0.46)[stage - 2]
            if detail == 2:
                return cross(g, h * 0.9, 0.55, (0.4, 0.9))
            for p in spots("6", rng, 0.025):
                bushy_plant(g, p, h * rng.uniform(0.85, 1.05), (3, 2)[detail], 3, 0.09, 0.06, detail, rng,
                            stem_lean=0.2, droop=0.35, spread=1.2)
            return g
        return build

    def peanuts(stage):
        def build(detail):
            rng = random.Random(2200 + stage * 10 + detail)
            g = Geo()
            h = (0.2, 0.26)[stage - 2]
            if detail == 2:
                return cross(g, h, 0.55, (0.45, 0.95))
            for p in spots("4", rng, 0.03):
                # Low and spreading: stems lean well out, leaves in pairs.
                for k in range((4, 2)[detail]):
                    a = 2 * math.pi * k / (4, 2)[detail] + rng.uniform(-0.4, 0.4)
                    out = Vector((math.cos(a), 0, math.sin(a)))
                    d = (UP * 0.8 + out).normalized()
                    top = p + d * h * rng.uniform(0.9, 1.1)
                    leaf(g, p, d, out, h, 0.012, (1.0, 1.0), 0.0, 0.0, (0.5, 0.7), False)
                    spray(g, top, UP, out, rng, n=(4, 2)[detail], length=0.08, width=0.05, spread=0.8, bend=0.3,
                          lift=0.3, shade=(0.55, 1.0), profile=SMALL, crease=detail == 0)
                    if detail == 0:
                        spray(g, p + d * h * 0.55, UP, out, rng, n=3, length=0.07, width=0.045, spread=0.9, bend=0.3,
                              lift=0.35, shade=(0.5, 0.95), profile=SMALL)
            return g
        return build

    def peanut_flowers(detail):
        rng = random.Random(2233 + detail)
        g = Geo()
        if detail == 2:
            return g
        for p in spots("4", rng, 0.03):
            for k in range(3 if detail == 0 else 1):
                at = p + Vector((rng.uniform(-0.1, 0.1), rng.uniform(0.06, 0.14), rng.uniform(-0.1, 0.1)))
                prof = [(0.008, 0.0, 1.0), (0.004, 0.018, 1.0), (0.0, 0.008, 0.85), (-0.006, 0.0, 0.7)]
                g.lathe(at, prof, 5, smooth=False)
        return g

    # ------------------------------------------------------------ the models
    def one(build, h):
        return lambda: [("", cells_for(h), free(build))]

    def two(build, h, group, extra, hx):
        return lambda: [("", cells_for(h), free(build)), (group, cells_for(hx), free(extra))]

    out = {
        "crop_sprouts": one(sprouts, 0.1),
        "crop_grain_1": one(grain("wheat", 1), 0.25),
        "crop_maize_1": one(maize(1), 0.3),
        "crop_leaf_1": one(leafy_young, 0.15),
        "crop_bush_1": one(bush_young, 0.25),
        "crop_wheat_2": one(grain("wheat", 2), 0.5), "crop_wheat_3": one(grain("wheat", 3), 0.7),
        "crop_barley_2": one(grain("barley", 2), 0.5), "crop_barley_3": one(grain("barley", 3), 0.7),
        "crop_rye_2": one(grain("rye", 2), 0.5), "crop_rye_3": one(grain("rye", 3), 0.7),
        "crop_maize_2": one(maize(2), 1.1), "crop_maize_3": two(maize(3), 1.6, "cobs", maize_cobs, 1.1),
        "crop_carrot_2": one(carrot(2), 0.3), "crop_carrot_3": two(carrot(3), 0.4, "roots", carrot_roots, 0.1),
        "crop_potato_2": one(potato(2), 0.5), "crop_potato_3": two(potato(3), 0.7, "flowers", potato_flowers, 0.7),
        "crop_onion_2": one(onion(2), 0.3), "crop_onion_3": two(onion(3), 0.4, "bulbs", onion_bulbs, 0.1),
        "crop_cabbage_2": one(cabbage(2), 0.3), "crop_cabbage_3": two(cabbage(3), 0.4, "head", cabbage_head, 0.2),
        "crop_beans_2": one(beans(2), 0.5),
        "crop_beans_3": two(beans(3), 0.6, "pods", pods(2033, 3, 0.11, 0.009, 1.0, 0.2, 0.45), 0.6),
        "crop_soybeans_2": one(soybeans(2), 0.4),
        "crop_soybeans_3": two(soybeans(3), 0.5, "pods", pods(2133, 4, 0.045, 0.011, 0.6, 0.12, 0.38), 0.4),
        "crop_peanuts_2": one(peanuts(2), 0.3),
        "crop_peanuts_3": two(peanuts(3), 0.3, "flowers", peanut_flowers, 0.15),
    }
    return out


# Preview colours for the crop models and their produce groups (the game sets its own from features.json).
PREVIEW = {
    "crop_sprouts": "#7cc054", "crop_grain_1": "#70b648", "crop_maize_1": "#68aa42", "crop_leaf_1": "#6eb04a",
    "crop_bush_1": "#68a846",
    "crop_wheat_2": "#7ab24c", "crop_wheat_3": "#d8b458", "crop_barley_2": "#76b050", "crop_barley_3": "#ceaa5c",
    "crop_rye_2": "#6ca460", "crop_rye_3": "#baa670",
    "crop_maize_2": "#60a040", "crop_maize_3": "#649c3e", "cobs": "#e4c660",
    "crop_carrot_2": "#589a40", "crop_carrot_3": "#54963e", "roots": "#e47e2c",
    "crop_potato_2": "#508c3e", "crop_potato_3": "#4c883c", "flowers": "#eeeef8",
    "crop_onion_2": "#6cac62", "crop_onion_3": "#68a660", "bulbs": "#c89a70",
    "crop_cabbage_2": "#7aac6e", "crop_cabbage_3": "#76a86c", "head": "#aad28e",
    "crop_beans_2": "#5c9a42", "crop_beans_3": "#5a9640", "pods": "#7cb454",
    "crop_soybeans_2": "#629644", "crop_soybeans_3": "#609242",
    "crop_peanuts_2": "#6aa248", "crop_peanuts_3": "#68a046",
}
