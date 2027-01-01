#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "esp_http_server.h"

/*
 * Every address of the setup page goes through here, before its handler:
 *  - only requests from the page itself: a web page open in the same browser
 *    could send commands to the box, or read from it with a DNS name that it
 *    points at the box
 *  - what needs the release by the small ear (backup.c): installing a
 *    firmware and the factory reset, always; and every change while the setup mode was started
 *    from afar (Home Assistant, teddyCloud), nobody was at the box then
 */

/* as httpd_register_uri_handler(); the handler must not use user_ctx */
esp_err_t portal_register(httpd_handle_t server, const httpd_uri_t *uri);

/* remote: started from afar; name: the box in the home network
   ("teddybox-xxxx", empty in the hotspot); ip: where the page is;
   restarting: once true, changes are refused, the restart would cut them off */
void portal_guard_init(bool remote, const char *name, const char *ip, const volatile bool *restarting);
bool portal_remote(void);

/* the rules, without a web server */
bool portal_host_ok(const char *host, const char *name);
bool portal_origin_ok(const char *origin, const char *host);
bool portal_needs_ear(const char *uri, bool post, bool remote);
