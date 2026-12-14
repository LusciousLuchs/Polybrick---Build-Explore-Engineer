#!/usr/bin/env python3
"""Writes src/render/PbShaders.hpp from Foundry's copies of PolyBrick's shaders (external/foundry/shaders/polybrick).

Foundry finds a precompiled shader by the exact text the game passes to LoadShaderFromMemory, so the game's strings
must match those files byte for byte. To change a shader: edit it in Foundry, run Foundry's `tools/shaders.py build`,
commit there, update the submodule here, then run this script.
"""
import os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "external", "foundry", "shaders", "polybrick")
out = ["""// PolyBrick's own shaders. Foundry precompiles them (external/foundry/shaders/polybrick) and finds them by the exact
// source text, so these strings are copied from those files byte for byte (tools/pb_shaders.py writes this file).
#pragma once

namespace pb {
"""]
for name in ("litvc", "terrain", "water"):
    for stage in ("vs", "fs"):
        text = open(os.path.join(SRC, f"{name}.{stage}.glsl"), newline="").read()
        out.append(f'inline const char* const kPb_{name}_{stage} = R"GLSL({text})GLSL";\n')
out.append("}  // namespace pb\n")
open(os.path.join(ROOT, "src", "render", "PbShaders.hpp"), "w", newline="\n").write("".join(out))
