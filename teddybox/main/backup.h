#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_http_server.h"

/* setup mode: backup of the certificates and the whole flash, released by
   pressing the small ear (see backup.c) */
esp_err_t backup_register(httpd_handle_t server);
uint32_t backup_flash_size(void);
/* the small ear was pressed for the release (10 minutes), and it was asked for
   by the device this request comes from; also needed for patching the original
   firmware, and see portal_guard.h */
bool backup_unlocked(httpd_req_t *req);

#ifdef TEDDYBOX_QEMU_TEST
void backup_test_unlock(void);
#endif
