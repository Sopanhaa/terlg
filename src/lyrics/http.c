#include "lyrics/http.h"
#include "util/process.h"
#include "util/text.h"
#include "version.h"

#include <string.h>

void tl_url_encode(tl_str *out, tl_sv text) {
    static const char hex[] = "0123456789ABCDEF";
    for (size_t i = 0; i < text.len; ++i) {
        const unsigned char ch = (unsigned char)text.data[i];
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-' ||
            ch == '.' || ch == '_' || ch == '~') {
            tl_str_push(out, (char)ch);
        } else if (ch == ' ') {
            tl_str_push(out, '+');
        } else {
            tl_str_push(out, '%');
            tl_str_push(out, hex[ch >> 4]);
            tl_str_push(out, hex[ch & 15]);
        }
    }
}

/* Separates curl's output into the body and the status appended after it. */
static void read_output(tl_sv output, tl_http_response *response) {
    size_t separator = output.len;
    while (separator && output.data[separator - 1] != '\n') --separator;
    if (!separator) {
        tl_str_append_c(&response->error, "Missing HTTP response status");
        return;
    }
    const tl_sv code = tl_sv_sub(output, separator, TL_NPOS);
    int status = 0;
    bool valid = code.len == 3;
    for (size_t i = 0; valid && i < code.len; ++i) {
        valid = code.data[i] >= '0' && code.data[i] <= '9';
        status = status * 10 + (code.data[i] - '0');
    }
    if (!valid) {
        tl_str_append_c(&response->error, "Invalid HTTP response status");
        return;
    }
    response->status = status;
    tl_str_append(&response->body, tl_sv_sub(output, 0, separator - 1));
}

tl_http_response tl_http_get(void *context, const char *url, double timeout, const tl_cancel *cancel) {
    (void)context;
    tl_http_response response = {0};
    tl_str limit = {0};
    tl_str_appendf(&limit, "%f", timeout);
    const tl_sv args[] = {
        tl_sv_c("curl"), tl_sv_c("--silent"), tl_sv_c("--show-error"), tl_sv_c("--location"),
        tl_sv_c("--max-time"), tl_str_sv(&limit),
        tl_sv_c("--user-agent"), tl_sv_c("TerminalLyrics/" TERLG_VERSION " (https://lrclib.net/docs)"),
        tl_sv_c("--header"), tl_sv_c("Accept: application/json"),
        tl_sv_c("--write-out"), tl_sv_c("\n%{http_code}"), tl_sv_c("--"), tl_sv_c(url),
    };
    tl_process_result result = tl_run_process(args, sizeof args / sizeof *args, timeout + 0.1, cancel);
    if (result.timed_out) {
        tl_str_append_c(&response.error, "Request timed out");
    } else if (!result.cancelled && result.exit_code != 0) {
        const tl_sv message = tl_trim(tl_str_sv(&result.error));
        if (message.len) tl_str_append(&response.error, message);
        else tl_str_appendf(&response.error, "curl failed (exit %d)", result.exit_code);
    } else if (!result.cancelled) {
        read_output(tl_str_sv(&result.output), &response);
    }
    tl_process_result_free(&result);
    tl_str_free(&limit);
    return response;
}

void tl_http_response_free(tl_http_response *response) {
    tl_str_free(&response->body);
    tl_str_free(&response->error);
}
