#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "esp_log.h"
#include "backup.h"
#include "i18n.h"
#include "portal_guard.h"

static const char *TAG = "Setup";

static bool remote_start;
static const char *box_name = "";
static const char *box_ip = "";
static const volatile bool *restart_soon;

void portal_guard_init(bool remote, const char *name, const char *ip, const volatile bool *restarting)
{
    restart_soon = restarting;
    remote_start = remote;
    box_name = name;
    box_ip = ip;
}

bool portal_remote(void)
{
    return remote_start;
}

/* an IPv4 address, or the box's own name, alone or with an ending that only
   exists in home networks. A name somebody else can register is not taken:
   it could point at the box while the page behind it is his. */
bool portal_host_ok(const char *host, const char *name)
{
    static const char *const local[] = {"local", "lan", "home", "internal", "localdomain", "home.arpa", "fritz.box", "speedport.ip"};
    size_t n = strcspn(host, ":");
    if (host[n] && strspn(host + n + 1, "0123456789") != strlen(host + n + 1))
    {
        return false;
    }
    if (n && strspn(host, "0123456789.") == n)
    {
        return true;
    }
    size_t k = strlen(name);
    if (!k || n < k || strncasecmp(host, name, k))
    {
        return false;
    }
    if (n == k)
    {
        return true;
    }
    for (size_t i = 0; i < sizeof(local) / sizeof(local[0]); i++)
    {
        if (host[k] == '.' && n - k - 1 == strlen(local[i]) && !strncasecmp(host + k + 1, local[i], n - k - 1))
        {
            return true;
        }
    }
    return false;
}

bool portal_origin_ok(const char *origin, const char *host)
{
    return !strncasecmp(origin, "http://", 7) && !strcasecmp(origin + 7, host);
}

static bool is(const char *uri, const char *path)
{
    size_t n = strcspn(uri, "?");
    return n == strlen(path) && !strncmp(uri, path, n);
}

bool portal_needs_ear(const char *uri, bool post, bool remote)
{
    if (!post || is(uri, "/api/backup/unlock") || is(uri, "/api/cloudcheck"))
    {
        return false;
    }
    return remote || is(uri, "/api/firmware") || is(uri, "/api/firmware/fetch") || is(uri, "/api/reset") || is(uri, "/api/cloudreset");
}

static bool refuse(httpd_req_t *req, bool ear, const char *error)
{
    char buf[200];
    snprintf(buf, sizeof(buf), "{\"ok\":false,\"needs_ear\":%s,\"error\":\"%s\"}", ear ? "true" : "false", error);
    httpd_resp_set_status(req, "403 Forbidden");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, buf);
    return false;
}

/* answers what is refused; not inlined, its buffers must not stay on the stack
   while the handler runs */
static bool __attribute__((noinline)) allowed(httpd_req_t *req)
{
    char host[80] = "", origin[96] = "";
    esp_err_t h = httpd_req_get_hdr_value_str(req, "Host", host, sizeof(host));
    esp_err_t o = httpd_req_get_hdr_value_str(req, "Origin", origin, sizeof(origin));
    /* no Host: not a browser */
    if (h != ESP_ERR_NOT_FOUND && (h != ESP_OK || !portal_host_ok(host, box_name)))
    {
        if (is(req->uri, "/"))
        {
            /* a name given in the router, or a phone in the hotspot */
            char url[40];
            snprintf(url, sizeof(url), "http://%s/", box_ip);
            httpd_resp_set_status(req, "302 Found");
            httpd_resp_set_hdr(req, "Location", url);
            httpd_resp_send(req, NULL, 0);
            return false;
        }
        ESP_LOGW(TAG, "Refused: %s for another host name", req->uri);
        return refuse(req, false, L("Please open the page with the IP address of the box", "Bitte die Seite über die IP-Adresse der Box öffnen"));
    }
    if (o != ESP_ERR_NOT_FOUND && (o != ESP_OK || !portal_origin_ok(origin, host)))
    {
        ESP_LOGW(TAG, "Refused: %s from another web page", req->uri);
        return refuse(req, false, L("Not from the setup page", "Nicht von der Setup-Seite"));
    }
    if (req->method == HTTP_POST && restart_soon && *restart_soon)
    {
        return refuse(req, false, L("The box is restarting", "Die Box startet gerade neu"));
    }
    if (portal_needs_ear(req->uri, req->method == HTTP_POST, remote_start) && !backup_unlocked(req))
    {
        return refuse(req, true, L("Please confirm with the small ear on the box", "Bitte mit dem kleinen Ohr an der Box bestätigen"));
    }
    return true;
}

static esp_err_t guard(httpd_req_t *req)
{
    return allowed(req) ? ((esp_err_t (*)(httpd_req_t *))req->user_ctx)(req) : ESP_OK;
}

esp_err_t portal_register(httpd_handle_t server, const httpd_uri_t *uri)
{
    httpd_uri_t u = *uri;
    u.user_ctx = (void *)uri->handler;
    u.handler = guard;
    return httpd_register_uri_handler(server, &u);
}
