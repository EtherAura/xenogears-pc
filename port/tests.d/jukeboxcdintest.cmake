# Jukebox track changes with synthetic XA and the player's own SPU and clock.
# test: plain extras
xg_port_test(jukeboxcdintest src/extras/test/jukeboxcdintest.cpp CXX GC
    PORT src/extras/jukebox.c src/cd/xa.c src/cd/swapbytes.c
    src/system/world.c src/system/hw.c src/system/libapi.c src/system/spu.c src/system/settings.c
    src/spu/core.c src/spu/cdin.c src/spu/voice.c src/spu/reverb.c src/spu/tables.c src/spu/binaural.c
    INCLUDES "${XG_EXTRAS_DIR}" "${XG_IMGUI_DIR}" LIBS SDL3::SDL3 m)
