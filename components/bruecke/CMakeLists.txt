# Brücke - phone link (docs/concept/bruecke-protocol.md). proto/kjson/msg/
# crc32 are plain C (host tests in tests/host/test_bruecke.c); gatt.c is
# the NimBLE GATT server.
idf_component_register(
    SRCS "proto.c" "kjson.c" "msg.c" "crc32.c" "gatt.c"
    INCLUDE_DIRS "include"
    REQUIRES werk core
    PRIV_REQUIRES bt app_update esp_partition
)
