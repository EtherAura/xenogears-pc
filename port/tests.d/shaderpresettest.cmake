# The shader looks a player saves (system/settings.c's present_shader_user_preset_* keys): their names and parameters
# over an edit, a rename, a deletion and a restart, and the settings file itself: its default path, none at all, CRLF
# line ends, a damaged line, a blank look. All in the scratch folder it gets as its argument.
# test: planned
# run: shaderpresettest {scratch}
xg_port_test(shaderpresettest src/system/test/shaderpresettest.c PORT src/system/settings.c LIBS SDL3::SDL3)
