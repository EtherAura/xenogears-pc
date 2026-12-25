# The lists of fields the scene effects go by (gpu/outdoor_fields.h): sorted, each field once, the forests outdoors by
# day, the Stalactite Cavern not.
# test: plain
xg_port_test(outdoor_fieldstest src/gpu/test/outdoor_fieldstest.c LIBS m)
