/* Home Assistant commands: topic and payload from the MQTT broker */
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include "mqtt_ha_payload.h"

/* first byte: topic prefix (2 bits) and where topic and payload split */
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 2)
        return 0;
    static const char *bases[] = {"", "teddybox/aabbccddeeff/", "teddybox/aabbccddeeff/cmd/", "homeassistant/"};
    ha_ctx_t ctx = {"teddybox_aabbccddeeff", "teddybox/aabbccddeeff", "homeassistant", "testver", 80};
    const char *base = bases[data[0] & 3];
    size_t rest = size - 1, split = (data[0] >> 2) % (rest + 1);
    size_t blen = strlen(base), tlen = blen + split, dlen = rest - split;
    /* exact-size copies without a terminating NUL, as the MQTT client delivers them */
    char *topic = malloc(tlen + 1), *payload = malloc(dlen + 1);
    memcpy(topic, base, blen);
    memcpy(topic + blen, data + 1, split);
    memcpy(payload, data + 1 + split, dlen);
    int v = 0;
    ha_parse_command(&ctx, topic, (int)tlen, payload, (int)dlen, &v);
    free(topic);
    free(payload);
    return 0;
}
