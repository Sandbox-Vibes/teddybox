/* POST /api/save of setup_portal.c: the stored MQTT password only goes to the
   broker it was entered for */
#include "../fuzz/fuzz_portal.c"
static bool save(const char *b)
{
    for (int i = 0; i < n_uris; i++)
        if (!strcmp(uris[i].uri, "/api/save"))
        {
            in = (const uint8_t *)b, in_len = strlen(b), piece = 100000, out_len = 0;
            httpd_req_t r = {.content_len = in_len, .query = "", .uri = "/api/save", .method = HTTP_POST, .user_ctx = uris[i].user_ctx, .host = "192.168.1.9"};
            uris[i].handler(&r);
            return strstr(out, "\"ok\":true") != NULL;
        }
    return false;
}
static int fails;
/* body, saved?, password after the restart */
static void check(const char *b, bool ok, const char *pass)
{
    settings_t *s = settings_get_mutable();
    strcpy(s->mqtt_host, "ha.local"), strcpy(s->mqtt_user, "ha"), strcpy(s->mqtt_pass, "example"), strcpy(s->cloud_host, "tc.local");
    s->mqtt_port = 1883;
    settings_save_ini(SETTINGS_INI_PATH);
    bool r = save(b);
    settings_init();
    settings_load_ini();
    bool good = r == ok && !strcmp(settings_get()->mqtt_pass, pass) && (ok || !strcmp(settings_get()->mqtt_host, "ha.local"));
    fails += !good;
    printf("%s %s\n", good ? "ok  " : "FAIL", b);
}
int main(void)
{
    sd_new();
    sim_mkdir("/sdcard/CONTENT");
    sim_mkdir("/sdcard/teddybox");
    settings_init();
    cJSON_InitHooks(&(cJSON_Hooks){json_alloc, sim_free});
    setup_portal_register(NULL);
    strcpy(ssid_now, "home");
    check("{\"mqtt_host\":\"ha.local\",\"mqtt_port\":1883,\"mqtt_user\":\"ha\",\"mqtt_pass\":\"\"}", true, "example");
    check("{\"mqtt_host\":\"HA.local\",\"mqtt_user\":\"other\"}", true, "example");
    check("{\"mqtt_host\":\"203.0.113.9\",\"mqtt_user\":\"ha\"}", false, "example");
    check("{\"mqtt_host\":\"203.0.113.9\"}", false, "example");
    check("{\"mqtt_host\":\"ha.local\",\"mqtt_port\":1884,\"mqtt_user\":\"ha\",\"mqtt_pass\":\"\"}", false, "example");
    check("{\"mqtt_host\":\"203.0.113.9\",\"mqtt_user\":\"ha\",\"mqtt_pass\":\"new\"}", true, "new");
    check("{\"mqtt_host\":\"203.0.113.9\",\"mqtt_user\":\"\"}", true, "");
    check("{\"mqtt_host\":\"\",\"mqtt_user\":\"ha\"}", true, "example");
    if (fails == 0 && save("{\"mqtt_host\":\"203.0.113.9\",\"mqtt_user\":\"ha\"}"))
    {
        fails++;
        puts("FAIL switched off first, then a new server");
    }
    sd_remove();
    printf("MQTT password: %d failed\n", fails);
    return fails != 0;
}
