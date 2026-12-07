#pragma once
typedef struct { int slap_level; int tilt_level; int slap_reverse; } settings_t;
const settings_t *settings_get(void);
