#!/usr/bin/env python3
"""Bakes real-world elevation into the terrain patches PolyBrick's world generator uses (data/world/topo).

Each patch is a 256 x 256 grid of heights cut from a real place: rolling farmland, highlands, alpine ranges, canyon
country, tower karst. The generator (src/world/Topo.cpp) scatters them over a world, turned and mirrored, scaled down
to brick size, and blends them into the land, so hills have the shapes real hills have.

Source: the Terrain Tiles open dataset on AWS (terrarium encoding, height = R*256 + G + B/256 - 32768 metres), built
from SRTM, USGS NED/3DEP, ETOPO1, GMTED2010 and others; see data/world/topo/README.md for the attribution.

    python3 tools/bake_topo.py [--cache DIR]

Writes data/world/topo/<id>.r16 (little-endian uint16, the patch's lowest point 0 and its highest 65535, rows north
to south) and data/world/topo/patches.json (what each one is, where it is from, its real size and relief).
"""
import argparse
import io
import json
import math
import os
import sys
import urllib.request

import numpy as np
from PIL import Image

URL = "https://s3.amazonaws.com/elevation-tiles-prod/terrarium/{z}/{x}/{y}.png"
SIZE = 256

# id, name, place, family, latitude, longitude, zoom (12: ~10 km across, 11: ~20 km)
PATCHES = [
    # Rolling: low, soft hills and vales.
    ("val_dorcia", "Val d'Orcia", "Tuscany, Italy", "rolling", 43.065, 11.62, 12),
    ("palouse", "The Palouse", "Washington, USA", "rolling", 46.88, -117.22, 12),
    ("driftless", "The Driftless Area", "Wisconsin, USA", "rolling", 43.42, -90.88, 12),
    ("cotswolds", "The Cotswolds", "Gloucestershire, England", "rolling", 51.80, -2.05, 12),
    # Hills: steeper, with valleys between.
    ("yorkshire_dales", "Yorkshire Dales", "England", "hills", 54.26, -2.10, 11),
    ("black_forest", "Black Forest", "Baden-Wurttemberg, Germany", "hills", 47.98, 8.08, 12),
    ("great_smokies", "Great Smoky Mountains", "Tennessee, USA", "hills", 35.62, -83.50, 12),
    ("lake_district", "Lake District", "Cumbria, England", "hills", 54.48, -3.08, 11),
    # Highlands: big bare hills and glens.
    ("chaine_des_puys", "Chaine des Puys", "Auvergne, France", "highlands", 45.77, 2.97, 12),
    ("snowdonia", "Snowdonia", "Wales", "highlands", 53.07, -4.05, 11),
    # Mountains: alpine ranges.
    ("bernese_oberland", "Bernese Oberland", "Switzerland", "mountains", 46.56, 7.97, 11),
    ("dolomites", "Dolomites", "South Tyrol, Italy", "mountains", 46.52, 11.85, 11),
    ("front_range", "Front Range", "Colorado, USA", "mountains", 40.30, -105.68, 11),
    ("southern_alps", "Southern Alps", "New Zealand", "mountains", -43.60, 170.20, 11),
    # Dry country: mesas, buttes and canyons.
    ("monument_valley", "Monument Valley", "Arizona and Utah, USA", "canyon", 36.98, -110.10, 12),
    ("grand_canyon", "Grand Canyon", "Arizona, USA", "canyon", 36.08, -112.12, 12),
    # Tower karst: steep, round hills rising from flat ground.
    ("guilin", "Guilin karst", "Guangxi, China", "karst", 24.88, 110.45, 12),
]


def tile_xy(lat, lon, z):
    n = 2 ** z
    x = (lon + 180.0) / 360.0 * n
    r = math.radians(lat)
    y = (1.0 - math.asinh(math.tan(r)) / math.pi) / 2.0 * n
    return x, y


def fetch(z, x, y, cache):
    path = os.path.join(cache, f"{z}_{x}_{y}.png")
    if not os.path.exists(path):
        with urllib.request.urlopen(URL.format(z=z, x=x, y=y), timeout=60) as r:
            data = r.read()
        with open(path, "wb") as f:
            f.write(data)
    img = np.asarray(Image.open(path).convert("RGB"), dtype=np.float64)
    return img[:, :, 0] * 256.0 + img[:, :, 1] + img[:, :, 2] / 256.0 - 32768.0


def patch(lat, lon, z, cache):
    fx, fy = tile_xy(lat, lon, z)
    # The 3 x 3 tiles round the point, stitched, then a 256 x 256 cut centred on it.
    tx, ty = int(fx), int(fy)
    rows = []
    for dy in (-1, 0, 1):
        rows.append(np.concatenate([fetch(z, tx + dx, ty + dy, cache) for dx in (-1, 0, 1)], axis=1))
    big = np.concatenate(rows, axis=0)
    cx = int(round((fx - (tx - 1)) * 256)) - SIZE // 2
    cy = int(round((fy - (ty - 1)) * 256)) - SIZE // 2
    return big[cy:cy + SIZE, cx:cx + SIZE]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cache", default=os.path.join(os.path.dirname(__file__), "..", "build", "topo-cache"))
    args = ap.parse_args()
    root = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
    out_dir = os.path.join(root, "data", "world", "topo")
    os.makedirs(out_dir, exist_ok=True)
    os.makedirs(args.cache, exist_ok=True)
    entries = []
    for pid, name, place, family, lat, lon, z in PATCHES:
        h = patch(lat, lon, z, args.cache)
        # Clean up the odd void or spike: clamp to the 0.1st..99.9th percentile.
        lo, hi = np.percentile(h, 0.1), np.percentile(h, 99.9)
        h = np.clip(h, lo, hi)
        lo, hi = float(h.min()), float(h.max())
        norm = np.round((h - lo) / max(1e-6, hi - lo) * 65535.0).astype("<u2")
        with open(os.path.join(out_dir, pid + ".r16"), "wb") as f:
            f.write(norm.tobytes())
        mpp = 40075016.686 * math.cos(math.radians(lat)) / (256 * 2 ** z)  # metres per pixel on the ground
        entries.append({
            "id": pid, "name": name, "place": place, "family": family,
            "lat": lat, "lon": lon, "zoom": z, "size": SIZE,
            "metresPerPixel": round(mpp, 2), "lowM": round(lo, 1), "highM": round(hi, 1),
        })
        print(f"{pid:18s} {family:9s} {SIZE * mpp / 1000:5.1f} km across, {lo:6.0f}..{hi:6.0f} m (relief {hi - lo:5.0f} m)")
    doc = {
        "format": "polybrick.topo",
        "version": 1,
        "comment": "Written by tools/bake_topo.py. Real elevation, see README.md. Each <id>.r16 is size x size "
                   "little-endian uint16, lowM at 0 and highM at 65535, rows north to south.",
        "patches": entries,
    }
    with open(os.path.join(out_dir, "patches.json"), "w") as f:
        json.dump(doc, f, indent=1)
        f.write("\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
