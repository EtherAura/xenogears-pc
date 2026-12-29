# The same picture on a phone: into the app's cache folder, then to the gallery, with the test for the activity.
# test: planned
# run: picturefiletest_gallery {scratch}
xg_port_test(picturefiletest_gallery src/system/test/picturefiletest.c DEFINES PICTURE_GALLERY=1
    PORT src/gpu/dump.c src/system/settings.c LIBS SDL3::SDL3 m)
