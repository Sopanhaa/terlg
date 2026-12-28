#ifndef TL_LYRICS_HTTP_H
#define TL_LYRICS_HTTP_H

#include "util/cancel.h"
#include "util/str.h"

typedef struct {
    int status; /* HTTP status, or 0 when there was no response */
    tl_str body;
    tl_str error;
} tl_http_response;

/* Fetches a URL. Tests replace this to run without a network. */
typedef tl_http_response (*tl_http_get_fn)(void *context, const char *url, double timeout, const tl_cancel *cancel);

/* The real implementation, using curl. context is unused. */
tl_http_response tl_http_get(void *context, const char *url, double timeout, const tl_cancel *cancel);
void tl_http_response_free(tl_http_response *response);

void tl_url_encode(tl_str *out, tl_sv text);

#endif
