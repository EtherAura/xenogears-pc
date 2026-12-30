# Chest items and saved marks on made-up field scripts.
# test: plain extras
xg_port_test(extras_findstest src/extras/test/findstest.c PORT src/extras/finds.c src/extras/gallery_refs.c
    INCLUDES "${XG_EXTRAS_DIR}")
