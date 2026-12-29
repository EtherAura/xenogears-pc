# Which save states load here and why not, which only another version loads, the update note on those and what the
# menu's button deletes (stateusable.c; stateslots.c and stateportable.c included): a real slot file for each reason.
# test: plain
xg_port_test(stateusabletest src/system/test/stateusabletest.c PORT src/system/stateusable.c src/system/stateabout.c
    src/system/statefile.c src/system/statecodec.c src/system/stateconvert.c src/system/stateschema.c
    src/system/json.c src/system/settings.c src/system/release.c third_party/monocypher/monocypher.c
    third_party/monocypher/monocypher-ed25519.c LIBS SDL3::SDL3 m)
