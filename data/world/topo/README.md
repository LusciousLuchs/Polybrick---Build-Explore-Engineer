# Real-world terrain patches

New worlds (generator version 2) build their hills, highlands, canyons and mountains from these patches of real
elevation, scaled down to brick size and scattered over the land, turned and mirrored (`src/world/Topo.cpp`).

`patches.json` says where each one is from. `tools/bake_topo.py` downloads and bakes them again.

## Source and attribution

Elevation from the **Terrain Tiles** open dataset on AWS (https://registry.opendata.aws/terrain-tiles/), made by
Mapzen and now kept by the Linux Foundation, from these sources:

- SRTM: NASA and the U.S. Geological Survey. Public domain.
- 3DEP (formerly NED): U.S. Geological Survey. Public domain.
- ETOPO1: U.S. National Oceanic and Atmospheric Administration. Public domain.
- GMTED2010: U.S. Geological Survey and the National Geospatial-Intelligence Agency. Public domain.
- EU-DEM: produced using Copernicus data and information funded by the European Union.
- Other national datasets, as listed at https://github.com/tilezen/joerd/blob/master/docs/attribution.md

## Format

`<id>.r16`: `size` x `size` little-endian unsigned 16-bit heights, rows north to south. 0 is the patch's lowest point
(`lowM` metres above sea level) and 65535 its highest (`highM`). `metresPerPixel` is the real ground distance between
samples.
