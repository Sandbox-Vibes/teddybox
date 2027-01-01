#include "charger_sound.h"

bool charger_sound_step(charger_sound_t *c, int64_t now_us, bool charger)
{
    if (!c->known)
    {
        /* switched on while on the charger: no sound */
        c->known = true;
        c->last = c->connected = charger;
        c->changed = now_us;
    }
    if (charger != c->last)
    {
        c->last = charger;
        c->changed = now_us;
    }
    if (c->last == c->connected || now_us - c->changed < CHARGER_SOUND_STABLE_US)
    {
        return false;
    }
    c->connected = c->last;
    return c->connected;
}
