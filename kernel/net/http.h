#ifndef GEMOS_HTTP_H
#define GEMOS_HTTP_H

#include <stdint.h>

#define GEMOS_HTTP_URL_MAX 128U
int net_http_get(const char *url, const char *path);

#endif
