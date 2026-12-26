# Exits and save points read from made-up field scripts.
# test: plain
xg_port_test(fieldmarkstest src/extras/test/fieldmarkstest.c PORT src/extras/field_marks.c src/extras/gallery_refs.c
    INCLUDES "${XG_EXTRAS_DIR}")
