// PolyBrick for s&box. Code/Core is the game itself in plain C# (no Sandbox types: it also builds and runs its checks
// outside s&box, in Tests/); Code/Game is the s&box side (components, UI, input), which uses `using Sandbox;` itself.
global using System;
global using System.Collections.Generic;
global using System.Linq;
global using static PolyBrick.G;
// The C++ type names for indexes (core/parts/PartLibrary.hpp and the others), so translated code reads as the C++.
global using PartIndex = System.UInt32;
global using ConnTypeIndex = System.UInt16;
global using ColorIndex = System.UInt16;
global using MaterialIndex = System.UInt16;
global using PartId = System.UInt32;   // core/assembly/Scene.hpp: stable, never reused; 0 means "none" or the ground
global using FrameId = System.UInt16;
global using ItemIndex = System.UInt16;      // survival/Rules.hpp
global using StationIndex = System.UInt16;
global using ProcessIndex = System.UInt32;
global using CropIndex = System.UInt16;
