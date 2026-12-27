# Only the item window on the successful branch of a chest's interaction.
# test: plain
xg_gameplay_code(fieldchest_code "${CMAKE_CURRENT_SOURCE_DIR}/src/game/field/chest.c")
xg_port_test(fieldchesttest src/game/field/test/fieldchesttest.c $<TARGET_OBJECTS:fieldchest_code>)
