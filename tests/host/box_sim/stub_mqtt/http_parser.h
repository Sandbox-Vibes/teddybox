#pragma once
/* broker URIs, the box does not use them */
#include <stdint.h>
enum { UF_SCHEMA, UF_HOST, UF_PORT, UF_PATH, UF_QUERY, UF_FRAGMENT, UF_USERINFO, UF_MAX };
struct http_parser_url { uint16_t port; struct { uint16_t off, len; } field_data[UF_MAX]; };
#define http_parser_url_init(u) ((void)(u))
#define http_parser_parse_url(b, l, c, u) ((void)(u), 1)
