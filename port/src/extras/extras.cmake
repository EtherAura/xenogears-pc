# port/src/extras: the extras (the asset browser and the viewers), included by
# port/CMakeLists.txt after the settings menu's library.
#
# - C files join the platform layer: the game code they call (the sandbox's
#   decoders, the file system, LZSS) is then exported from its module by
#   tools/pc_link.py --platform, which only looks at the platform objects.
# - C++ files join the settings menu's library (`ui`): Dear ImGui and the
#   game's look (port/src/ui/skin.h).
# - GLSL shaders in shaders/ are compiled with glslc into SPIR-V word arrays
#   that view.cpp includes (build/.../extras_shaders/<name>.spv.inc).
#
# A viewer is one more .cpp (and .c) file here: nothing in this file changes.

set(XG_EXTRAS_DIR "${CMAKE_CURRENT_LIST_DIR}")

# The asset readers the system layer uses too (the Battle arena's roster,
# system/arena_roster.c; the boss gauntlet's scan, system/gauntlet.c; the
# game's text from field scripts, system/gametext.c): the disc and its files,
# the tables, the enemy records and sprites, the field scripts, the line a
# person says next (talk_next.c) and the sandbox their game code runs in. They
# join the platform layer in every build, with the extras or without them
# (xg-89ft.52).
set(XG_EXTRAS_READERS)
foreach(reader disc files sandbox vgpu tables tables_battle tables_sound sprites_enemy bestiary_data
        gallery_refs field_marks gallery_scan gallery_battle finds talk_next versus_list battling_gears gauntlet_bosses)
    list(APPEND XG_EXTRAS_READERS "${XG_EXTRAS_DIR}/${reader}.c")
endforeach()
target_sources(platform PRIVATE ${XG_EXTRAS_READERS})

# The rooms' areas join the settings menu's library in every build too: they
# name where a save state was made (ui/place_names.cpp). Standard library only.
set(XG_EXTRAS_PLACES "${XG_EXTRAS_DIR}/field_locations.cpp")
target_sources(ui PRIVATE "${XG_EXTRAS_PLACES}")
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    set(XG_EXTRAS_CXX_OPTIONS "-Wall;-Wextra;-Wno-unused-parameter")
    set_source_files_properties("${XG_EXTRAS_PLACES}" PROPERTIES COMPILE_OPTIONS "${XG_EXTRAS_CXX_OPTIONS}")
endif()

# -DXG_EXTRAS=OFF leaves the rest out: main.c (which also adds their GPU
# overlay), the menu and the Battle arena reach them through weak symbols, so
# the port builds and runs without them.
option(XG_EXTRAS "Build the extras (port/src/extras)" ON)
if(NOT XG_EXTRAS)
    return()
endif()

file(GLOB XG_EXTRAS_C CONFIGURE_DEPENDS "${XG_EXTRAS_DIR}/*.c")
list(REMOVE_ITEM XG_EXTRAS_C ${XG_EXTRAS_READERS})
file(GLOB XG_EXTRAS_CXX CONFIGURE_DEPENDS "${XG_EXTRAS_DIR}/*.cpp")
list(REMOVE_ITEM XG_EXTRAS_CXX "${XG_EXTRAS_PLACES}")
target_sources(platform PRIVATE ${XG_EXTRAS_C})
target_sources(ui PRIVATE ${XG_EXTRAS_CXX})
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    set_source_files_properties(${XG_EXTRAS_CXX} PROPERTIES COMPILE_OPTIONS "${XG_EXTRAS_CXX_OPTIONS}")
endif()

set(XG_EXTRAS_SHADER_OUT "${CMAKE_CURRENT_BINARY_DIR}/extras_shaders")
set(XG_EXTRAS_SHADER_INCS)
foreach(shader view.vert view.frag)
    set(out "${XG_EXTRAS_SHADER_OUT}/${shader}.spv.inc")
    add_custom_command(
        OUTPUT "${out}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${XG_EXTRAS_SHADER_OUT}"
        COMMAND Vulkan::glslc --target-env=vulkan1.3 -O -mfmt=c -o "${out}" "${XG_EXTRAS_DIR}/shaders/${shader}"
        DEPENDS "${XG_EXTRAS_DIR}/shaders/${shader}"
        ${XG_LOCAL_STEP}
        COMMENT "glslc extras ${shader}"
        VERBATIM
    )
    list(APPEND XG_EXTRAS_SHADER_INCS "${out}")
endforeach()
add_custom_target(extras_shaders DEPENDS ${XG_EXTRAS_SHADER_INCS})
add_dependencies(ui extras_shaders)
set_property(SOURCE src/extras/view.cpp src/gpu/test/spirvcompattest.c
    APPEND PROPERTY OBJECT_DEPENDS ${XG_EXTRAS_SHADER_INCS})
target_include_directories(ui PRIVATE "${XG_EXTRAS_SHADER_OUT}")
# ... and said in SPIR-V 1.3 too, with the renderer's (spirvcompattest, src/gpu/gpu.cmake; xg-mrj.3.5).
if(TARGET spirvcompattest)
    add_dependencies(spirvcompattest extras_shaders)
    target_include_directories(spirvcompattest PRIVATE "${XG_EXTRAS_SHADER_OUT}")
    target_compile_definitions(spirvcompattest PRIVATE XG_SPV_EXTRAS)
endif()

# The extras' tests (xg_port_test, port/CMakeLists.txt; not part of `all`): their C files from port_test_code
# (PORT), their C++ files compiled by each test.

# The writers on known data: test/writertest.c.
xg_port_test(extras_modelpackettest src/extras/test/modelpackettest.c LIBS m)
xg_port_test(extras_modeltrstest src/extras/test/modeltrstest.c LIBS m)
xg_port_test(extras_writertest src/extras/test/writertest.c PORT src/extras/writers.c LIBS SDL3::SDL3 m)

# The speaker's line of a field's talk text, each font's quote and two-byte
# codes, on made-up bytes (npc_speaker.h; xg-4ft6f).
xg_port_test(extras_npcspeakertest src/extras/test/npcspeakertest.c)

# Compare the viewers' rates and export default with the actual runtime clock.
# Only the clock/rate functions are retained; no disc or game is needed (tables.c
# and hw.c compiled here, with the test's options: on Windows without unwind tables).
xg_port_test(extras_ratestest src/extras/test/ratestest.c src/extras/tables.c src/system/hw.c GC
    LIBS SDL3::SDL3 m)
target_compile_options(extras_ratestest PRIVATE $<$<BOOL:${WIN32}>:-fno-asynchronous-unwind-tables;-fno-unwind-tables>)

# Battle effect payload bounds and commands requiring unavailable context.
xg_port_test(extras_enemyspritestest src/extras/test/enemyspritestest.c PORT src/extras/sprites_enemy.c
    INCLUDES "${XG_EXTRAS_DIR}")

xg_port_test(extras_battlefxtest src/extras/test/battlefxtest.c PORT src/extras/battlefx_decode.c
    INCLUDES "${XG_EXTRAS_DIR}")

# Navigation lifecycle, ownership and rollback without a disc image or GPU.
xg_port_test(extras_navigationtest src/extras/test/navigationtest.cpp src/extras/navigation.cpp CXX
    INCLUDES "${XG_EXTRAS_DIR}")

xg_port_test(extras_field_assetstest src/extras/test/field_assetstest.c PORT src/extras/field_assets.c
    INCLUDES "${XG_EXTRAS_DIR}")

xg_port_test(extras_bookmarktest src/extras/test/bookmarktest.cpp src/extras/bookmarks.cpp src/extras/verbs.cpp CXX
    INCLUDES "${XG_EXTRAS_DIR}")

xg_port_test(extras_spritecataloguetest src/extras/test/spritecataloguetest.cpp src/extras/sprites_catalogue.cpp CXX
    INCLUDES "${XG_EXTRAS_DIR}")

xg_port_test(extras_fieldlocationstest src/extras/test/fieldlocationstest.cpp src/extras/field_locations.cpp CXX
    INCLUDES "${XG_EXTRAS_DIR}")

xg_port_test(extras_manifesttest src/extras/test/manifesttest.cpp src/extras/export_manifest.cpp CXX
    INCLUDES "${XG_EXTRAS_DIR}")

xg_port_test(extras_observetest src/extras/test/observetest.c PORT src/extras/observe.c INCLUDES "${XG_EXTRAS_DIR}")

# The Battle arena's versus formations on made-up battle tables, with the disc
# and the bestiary's names stubbed (versus_list.c).
xg_port_test(extras_versuslisttest src/extras/test/versuslisttest.c PORT src/extras/versus_list.c
    INCLUDES "${XG_EXTRAS_DIR}")

# The jukebox's sample bank lists on made-up scores and effect banks, with
# made-up driver tables of the test's own (jukebox_banks.c).
xg_port_test(extras_jukeboxbankstest src/extras/test/jukeboxbankstest.c PORT src/extras/jukebox_banks.c
    INCLUDES "${XG_EXTRAS_DIR}")

xg_port_test(extras_field_scriptstest src/extras/test/field_scriptstest.c PORT src/extras/gallery_refs.c
    INCLUDES "${XG_EXTRAS_DIR}")

# The battle's move selection read from made-up command, level-up and
# script data (battle_moves.c).
xg_port_test(extras_battlemovestest src/extras/test/battlemovestest.c PORT src/extras/battle_moves.c
    INCLUDES "${XG_EXTRAS_DIR}")

# The gauntlets' boss list with realloc failing on a chosen call and the disc
# readers stubbed; the test includes gauntlet_bosses.c itself (xg-ijoea).
xg_port_test(extras_gauntletbossestest src/extras/test/gauntletbossestest.c INCLUDES "${XG_EXTRAS_DIR}")

# The gallery's movie list on made-up streams with stretches of sound; the test
# includes gallery_scan.c itself, its disc readers stubbed (xg-4478j).
xg_port_test(extras_galleryscantest src/extras/test/galleryscantest.c PORT src/extras/gallery_refs.c
    src/extras/gallery_battle.c INCLUDES "${XG_EXTRAS_DIR}" LIBS SDL3::SDL3)

# The map viewer's overlay lines, cut at the near plane and at the coordinate
# limit (map_line.h; xg-9e345).
xg_port_test(extras_maplinetest src/extras/test/maplinetest.c INCLUDES "${XG_EXTRAS_DIR}" LIBS m)

# The world map viewer's exit and landmark lines: a mark half a map away kept
# whole, its lines cut rather than dropped (world_line.h; xg-hvvc6).
xg_port_test(extras_worldlinetest src/extras/test/worldlinetest.c INCLUDES "${XG_EXTRAS_DIR}" LIBS m)

# The map viewer's free camera: its right and up as the screen shows them, for
# fields and for the world map (orbit_axes.h; xg-jkngh).
xg_port_test(extras_orbitaxestest src/extras/test/orbitaxestest.c INCLUDES "${XG_EXTRAS_DIR}" LIBS m)

# The model viewer's units for a small field model, and points the GTE projects
# in them (view_units.h; xg-66csl).
xg_port_test(extras_viewunitstest src/extras/test/viewunitstest.c PORT src/gte/gte.c src/gte/precision.c
    INCLUDES "${XG_EXTRAS_DIR}" LIBS m)

# The radius the model viewer frames a scene by: a small model without a
# skeleton by its own size (frame_radius.h; xg-pvjre).
xg_port_test(extras_frameradiustest src/extras/test/frameradiustest.c INCLUDES "${XG_EXTRAS_DIR}" LIBS m)

# The model viewer's texture page: a bookmark's comes back, also before the
# pages are listed (page_pick.h; xg-rzl94).
xg_port_test(extras_pagepicktest src/extras/test/pagepicktest.cpp CXX INCLUDES "${XG_EXTRAS_DIR}")

# The sprite viewer's draw at a wanted zoom: a bookmark's kept over the fit of a
# new scene (zoomed_draw.h; xg-w7c70).
xg_port_test(extras_zoomeddrawtest src/extras/test/zoomeddrawtest.cpp CXX INCLUDES "${XG_EXTRAS_DIR}")

# The sprite viewer's picture rectangle: a PNG frame shows what an animation
# draws outside the held frames' box (export_rect.h; xg-cwyxj).
xg_port_test(extras_exportrecttest src/extras/test/exportrecttest.c INCLUDES "${XG_EXTRAS_DIR}" LIBS m)

# The sprite viewer's facing from one animation to the next: kept when the
# number of facings changes (facing_kept.h; xg-l0l0v).
xg_port_test(extras_facingkepttest src/extras/test/facingkepttest.c INCLUDES "${XG_EXTRAS_DIR}")

# The sprite viewer's animation after a PNG sheet or sequence: back at the step
# it was at (replay_to.h; xg-nrbob).
xg_port_test(extras_replaytotest src/extras/test/replaytotest.cpp CXX INCLUDES "${XG_EXTRAS_DIR}")

# The battle preview's shown scene: a PNG name of its own for each picture, and
# a refused load leaves the scene described (battle_shown.h; xg-297eh).
xg_port_test(extras_battleshowntest src/extras/test/battleshowntest.cpp CXX INCLUDES "${XG_EXTRAS_DIR}")

# The Attack viewer's Play button and its way back to a frame: the last frame or
# a failed preview starts over, a scene without a move loads again (battle_seek.h;
# xg-er1pm).
xg_port_test(extras_battleseektest src/extras/test/battleseektest.cpp CXX INCLUDES "${XG_EXTRAS_DIR}")

# The battle preview's grouped moves, enemy list and first load on made-up labels.
xg_port_test(extras_battlelisttest src/extras/test/battlelisttest.cpp CXX INCLUDES "${XG_EXTRAS_DIR}")

# The Attack viewer's playback speeds and the hold before a repeat.
xg_port_test(extras_battleclocktest src/extras/test/battleclocktest.cpp CXX INCLUDES "${XG_EXTRAS_DIR}")

# The model viewer's Play button: a program that ended with Loop off starts
# over (play_press.h; xg-n5kez).
xg_port_test(extras_playpresstest src/extras/test/playpresstest.c INCLUDES "${XG_EXTRAS_DIR}")

# The battle effects' Play button: an effect at the last tick or with a full
# sprite heap starts over (play_press.h; xg-gtcyo).
xg_port_test(extras_fxplaytest src/extras/test/fxplaytest.c INCLUDES "${XG_EXTRAS_DIR}")

# The map viewer's scene export: a trigger zone's two triangles face up
# (scene_faces.h; xg-tjfvc).
xg_port_test(extras_scenefacestest src/extras/test/scenefacestest.c INCLUDES "${XG_EXTRAS_DIR}")

# The map viewer's place of a world map landmark: the stored signs kept, and
# wrapped into the map (game/worldmap/mapsview_place.h; xg-mmwlu).
xg_port_test(extras_worldlandmarktest src/extras/test/worldlandmarktest.c
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/src/game/worldmap")

# The map viewer's list of world maps, the story stages and the special maps of
# modes 8 to 18, and the mode each starts in (game/worldmap/mapsview_modes.h;
# xg-ebwif).
xg_port_test(extras_worldstagestest src/extras/test/worldstagestest.c
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/src/game/worldmap")

# A field's exits and every zone and actor that leads to one, on made-up finds
# and with realloc failing on a chosen call (field_exits.h; xg-sbfej).
xg_port_test(extras_fieldexitstest src/extras/test/fieldexitstest.c INCLUDES "${XG_EXTRAS_DIR}")

# The growing arrays (grow.h) and the glTF writer's lists with realloc failing
# on a chosen call; the test includes writers.c itself (xg-nztgl).
xg_port_test(extras_growtest src/extras/test/growtest.c INCLUDES "${XG_EXTRAS_DIR}" LIBS SDL3::SDL3 m)

# The battle effects' bundles, offsets that wrap or end past the file refused;
# the test includes tables_battle.c itself, its disc readers stubbed (xg-y9myc).
xg_port_test(extras_battleeffecttest src/extras/test/battleeffecttest.c INCLUDES "${XG_EXTRAS_DIR}")

# The world map's battle places on a made-up world archive, zone offsets past
# its end or near INT32_MAX refused; the test includes bestiary_data.c itself,
# its disc readers stubbed (xg-p2zyg).
xg_port_test(extras_bestiary_datatest src/extras/test/bestiary_datatest.c INCLUDES "${XG_EXTRAS_DIR}")

xg_port_test(extras_bestiary_recordtest src/extras/test/bestiary_recordtest.c PORT src/extras/bestiary_record.c
    src/system/gameid.c INCLUDES "${XG_EXTRAS_DIR}" LIBS SDL3::SDL3)
