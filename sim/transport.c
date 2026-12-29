#include "transport.h"

#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char s_url[256];
static const char *s_error = "";
static CURL *s_curl;
static bool s_want_open;
static bool s_want_close;
static char *s_buffer;
static size_t s_length;

static void on_open(void *context)
{
    (void)context;
    s_want_open = true;
}

static void on_send(void *context, const char *text, size_t length)
{
    (void)context;
    size_t sent;
    if (s_curl) {
        curl_ws_send(s_curl, text, length, &sent, 0, CURLWS_TEXT);
    }
}

static void on_close(void *context)
{
    (void)context;
    s_want_open = false;
    s_want_close = true;
}

void transport_set_url(const char *websocket_url)
{
    snprintf(s_url, sizeof(s_url), "%s", websocket_url);
}

const char *transport_error(void)
{
    return s_error;
}

void transport_init(ha_client_config_t *config)
{
    config->open = on_open;
    config->send = on_send;
    config->close = on_close;
    curl_global_init(CURL_GLOBAL_DEFAULT);
}

static void hang_up(void)
{
    curl_easy_cleanup(s_curl);
    s_curl = NULL;
    s_length = 0;
    s_want_close = false;
}

static void connect_now(ha_client_t *client)
{
    s_want_open = false;
    hang_up();
    s_curl = curl_easy_init();
    curl_easy_setopt(s_curl, CURLOPT_URL, s_url);
    curl_easy_setopt(s_curl, CURLOPT_CONNECT_ONLY, 2L);
    curl_easy_setopt(s_curl, CURLOPT_CONNECTTIMEOUT, 5L);
    CURLcode code = curl_easy_perform(s_curl);
    s_error = code == CURLE_OK ? "" : "server cannot be reached";
    if (code == CURLE_OK) {
        ha_client_opened(client);
    } else {
        hang_up();
        ha_client_closed(client);
    }
}

void transport_poll(ha_client_t *client)
{
    if (s_want_open) {
        connect_now(client);
    }
    while (s_curl) {
        if (s_want_close) {
            hang_up();
            return;
        }
        char chunk[16384];
        size_t received = 0;
        const struct curl_ws_frame *frame;
        CURLcode code = curl_ws_recv(s_curl, chunk, sizeof(chunk), &received, &frame);
        if (code == CURLE_AGAIN) {
            return;
        }
        if (code != CURLE_OK || (frame->flags & CURLWS_CLOSE)) {
            hang_up();
            ha_client_closed(client);
            return;
        }
        if (!(frame->flags & (CURLWS_TEXT | CURLWS_CONT))) {
            continue;
        }
        s_buffer = realloc(s_buffer, s_length + received);
        memcpy(s_buffer + s_length, chunk, received);
        s_length += received;
        if (frame->bytesleft == 0 && !(frame->flags & CURLWS_CONT)) {
            size_t length = s_length;
            s_length = 0;
            ha_client_received(client, s_buffer, length);
        }
    }
}
