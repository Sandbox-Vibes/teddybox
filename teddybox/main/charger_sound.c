#include "charger_sound.h"

charger_sound_action_t charger_sound_step(charger_sound_t *c, int64_t now_us, bool charger)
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

    if (c->last != c->connected && now_us - c->changed >= CHARGER_SOUND_STABLE_US)
    {
        c->connected = c->last;
        if (c->connected)
        {
            c->start = now_us;
            c->second = false;
            return CHARGER_SOUND_TONE1;
        }
    }

    if (!c->start)
    {
        return CHARGER_SOUND_NONE;
    }
    int64_t ms = (now_us - c->start) / 1000 - CHARGER_SOUND_START2_MS;
    if (!c->second)
    {
        if (ms < 0)
        {
            return CHARGER_SOUND_NONE;
        }
        /* the fade counts from the real start of the second tone */
        c->second = true;
        c->start = now_us - CHARGER_SOUND_START2_MS * 1000LL;
        return CHARGER_SOUND_TONE2;
    }
    if (ms >= CHARGER_SOUND_T2_MS)
    {
        c->start = 0;
        return CHARGER_SOUND_NONE;
    }
    c->fade_ms = (uint32_t)ms;
    return CHARGER_SOUND_FADE;
}
