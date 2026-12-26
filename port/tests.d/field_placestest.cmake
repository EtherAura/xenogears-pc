# What kind of place a field is, for the scene effects that go by it (gpu/field_places.h): sorted, no field twice, the
# rooms at sea outdoors by day, and none of them nor a room with a pool among the places without water.
# test: plain
xg_port_test(field_placestest src/gpu/test/field_placestest.c LIBS m)
