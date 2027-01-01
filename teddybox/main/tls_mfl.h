#pragma once
#include <stdbool.h>

/* While on, the TLS connections this task opens send their common_name as the
   server name (SNI), but the certificate may be issued to another name. Its
   signature is checked as always. See tls_mfl.c */
void tls_name_unchecked(bool on);
