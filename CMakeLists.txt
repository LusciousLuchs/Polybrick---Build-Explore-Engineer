cmake_minimum_required(VERSION 3.24)
project(PolyBrick VERSION 0.22.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(POLYBRICK_BUILD_TESTS "Build PolyBrick tests" ON)

# Foundry engine, as a git submodule.
if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/external/foundry/CMakeLists.txt)
  message(FATAL_ERROR "Foundry is missing. Run: git submodule update --init")
endif()
set(FOUNDRY_BUILD_TESTS OFF CACHE BOOL "Build Foundry's own tests" FORCE)
add_subdirectory(external/foundry)

# yyjson (MIT, vendored in external/yyjson): the JSON reader for data packs and blueprints.
enable_language(C)
add_library(pb_yyjson STATIC external/yyjson/yyjson.c)
target_include_directories(pb_yyjson PUBLIC external/yyjson)

# pb_core: the construction core (lattice, part library, assemblies, commands, blueprints).
# Pure C++; it must not depend on world, gameplay or rendering code.
add_library(pb_core STATIC
  src/core/util/Json.cpp
  src/core/parts/PartLibrary.cpp
  src/core/assembly/Scene.cpp
  src/core/command/Commands.cpp
  src/core/blueprint/Blueprint.cpp)
target_include_directories(pb_core PUBLIC src)
target_link_libraries(pb_core PUBLIC foundry_core PRIVATE pb_yyjson)

# pb_net: client/server over a Transport (loopback now; a network transport in Phase 7).
add_library(pb_net STATIC src/net/Wire.cpp src/net/Session.cpp)
target_link_libraries(pb_net PUBLIC pb_core)

# pb_world: world generation and terrain (the ground of survival worlds). No rendering.
add_library(pb_world STATIC src/world/WorldGen.cpp src/world/Plates.cpp src/world/Topo.cpp src/world/Terrain.cpp
  src/world/TerrainMesher.cpp src/world/Climate.cpp src/world/Waves.cpp src/world/WaterSurface.cpp)
target_link_libraries(pb_world PUBLIC pb_core)

# pb_life: wildlife (species, behaviour, spawning, fights). No rendering.
add_library(pb_life STATIC src/life/Species.cpp src/life/Ecosystem.cpp)
target_link_libraries(pb_life PUBLIC pb_world)

# pb_survival: survival rules and world state (items, crafting, needs, saves). No rendering.
add_library(pb_survival STATIC src/survival/Rules.cpp src/survival/Inventory.cpp src/survival/Needs.cpp src/survival/Sky.cpp src/survival/Spoilage.cpp
  src/survival/SurvivalWorld.cpp src/survival/SurvivalSave.cpp src/survival/Vessel.cpp
  src/survival/SurvivalVessels.cpp src/survival/Farming.cpp)
target_link_libraries(pb_survival PUBLIC pb_world pb_life)

# pb_editor: editor logic with no rendering (snapping, settings), so it builds and tests anywhere.
add_library(pb_editor STATIC src/editor/Placer.cpp src/game/Walker.cpp src/app/Settings.cpp src/app/Controls.cpp src/app/Paths.cpp src/app/Updater.cpp)
target_link_libraries(pb_editor PUBLIC pb_net)
if(WIN32)
  target_link_libraries(pb_editor PUBLIC shell32 winhttp bcrypt)
endif()

# The game (Windows only: Foundry's renderer draws with Vulkan, Direct3D 12, Direct3D 11 or OpenGL on Windows).
set(PB_VERSION ${PROJECT_VERSION} CACHE STRING "Version shown in game and used by the updater")
if(WIN32 AND TARGET foundry_imgui)
  add_executable(polybrick WIN32
    src/app/main.cpp
    src/editor/Editor.cpp
    src/render/BrickRenderer.cpp
    src/render/TerrainRenderer.cpp
    src/render/WaterRenderer.cpp
    src/render/NatureRenderer.cpp
    src/render/NatureMesh.cpp
    src/render/CreatureRenderer.cpp
    src/render/HeldRenderer.cpp
    src/render/SkyRenderer.cpp
    src/render/HitEffects.cpp
    src/app/SettingsWindow.cpp
    src/app/ControlsInput.cpp
    src/game/SurvivalGame.cpp
    src/game/MainMenu.cpp
    packaging/polybrick.rc)
  enable_language(RC)
  string(REGEX MATCH "^([0-9]+)\\.([0-9]+)\\.([0-9]+)" _pbv "${PB_VERSION}")
  set(PB_VER_MAJOR ${CMAKE_MATCH_1})
  set(PB_VER_MINOR ${CMAKE_MATCH_2})
  set(PB_VER_PATCH ${CMAKE_MATCH_3})
  configure_file(packaging/pb_version.h.in ${CMAKE_CURRENT_BINARY_DIR}/pb_version.h @ONLY)
  set_source_files_properties(packaging/polybrick.rc PROPERTIES INCLUDE_DIRECTORIES ${CMAKE_CURRENT_BINARY_DIR})
  target_include_directories(polybrick PRIVATE external/foundry/examples)
  target_compile_definitions(polybrick PRIVATE PB_VERSION="${PB_VERSION}")
  target_link_libraries(polybrick PRIVATE pb_survival pb_editor foundry_imgui foundry_scene)
  if(MINGW)
    target_link_options(polybrick PRIVATE -static -mwindows)
  endif()
endif()

if(POLYBRICK_BUILD_TESTS)
  enable_testing()
  add_executable(core_tests tests/core_tests.cpp)
  target_link_libraries(core_tests PRIVATE pb_core)
  add_test(NAME core_tests COMMAND core_tests)

  add_executable(parts_tests tests/parts_tests.cpp)
  target_link_libraries(parts_tests PRIVATE pb_core foundry_scene)
  add_test(NAME parts_tests COMMAND parts_tests WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

  add_executable(scene_tests tests/scene_tests.cpp)
  target_link_libraries(scene_tests PRIVATE pb_core)
  add_test(NAME scene_tests COMMAND scene_tests WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

  add_executable(command_tests tests/command_tests.cpp)
  target_link_libraries(command_tests PRIVATE pb_core)
  add_test(NAME command_tests COMMAND command_tests WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

  add_executable(net_tests tests/net_tests.cpp)
  target_link_libraries(net_tests PRIVATE pb_net)
  add_test(NAME net_tests COMMAND net_tests WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

  add_executable(placer_tests tests/placer_tests.cpp)
  target_link_libraries(placer_tests PRIVATE pb_editor)
  add_test(NAME placer_tests COMMAND placer_tests WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

  add_executable(survival_tests tests/survival_tests.cpp)
  target_link_libraries(survival_tests PRIVATE pb_survival pb_editor)
  add_test(NAME survival_tests COMMAND survival_tests WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

  add_executable(vessel_tests tests/vessel_tests.cpp)
  target_link_libraries(vessel_tests PRIVATE pb_survival)
  add_test(NAME vessel_tests COMMAND vessel_tests WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

  add_executable(life_tests tests/life_tests.cpp)
  target_link_libraries(life_tests PRIVATE pb_life)
  add_test(NAME life_tests COMMAND life_tests WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

  add_executable(world_tests tests/world_tests.cpp)
  target_link_libraries(world_tests PRIVATE pb_world pb_editor)
  add_test(NAME world_tests COMMAND world_tests WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
endif()
