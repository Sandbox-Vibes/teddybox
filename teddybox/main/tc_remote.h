#pragma once

/* remote control through teddyCloud's web interface, see tc_remote.c */

/* starts the task if tc_remote and tc_web_port are set; after wifi_init() */
void tc_remote_init(void);
/* last status ("online": false) before power off, waits at most 4 s */
void tc_remote_shutdown(void);
