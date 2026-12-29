/* The client only sets wishes, because it may be called from the WebSocket task itself.
 * The network task fulfils them in link_poll(). */
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_tls_errors.h"
#include "esp_websocket_client.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "mbedtls/x509.h"
#include "net.h"

#define SEND_QUEUE_LENGTH 16
#define SEND_TIMEOUT_MS 5000
#define NETWORK_TIMEOUT_MS 10000
#define RECEIVE_CHUNK_BYTES 4096
#define TASK_STACK_BYTES 8192
#define OPCODE_CONTINUATION 0x0
#define OPCODE_TEXT 0x1

typedef struct {
    char *text;
    size_t length;
} outgoing_t;

static const char *TAG = "link";

static void (*s_wake)(void);
static const char *s_url = "";
static const char *s_ca_cert = "";
static esp_websocket_client_handle_t s_socket;
static QueueHandle_t s_outgoing;
static atomic_bool s_want_open, s_want_close;
static const char *_Atomic s_error = "";

/* Message that is being received. Only used by the WebSocket task. */
static struct {
    char *data;
    size_t length;
    bool dropped;
} s_incoming;

static void on_open(void *context)
{
    atomic_store(&s_want_open, true);
    s_wake();
}

static void on_close(void *context)
{
    atomic_store(&s_want_open, false);
    atomic_store(&s_want_close, true);
    s_wake();
}

static void on_send(void *context, const char *text, size_t length)
{
    outgoing_t message = {.text = malloc(length), .length = length};
    if (!message.text) {
        return;
    }
    memcpy(message.text, text, length);
    if (xQueueSend(s_outgoing, &message, 0) != pdTRUE) {
        ESP_LOGE(TAG, "send queue is full");
        free(message.text);
    }
    s_wake();
}

static void drop_outgoing(void)
{
    outgoing_t message;
    while (xQueueReceive(s_outgoing, &message, 0) == pdTRUE) {
        free(message.text);
    }
}

void link_init(ha_client_config_t *config, void (*wake)(void))
{
    s_wake = wake;
    s_outgoing = xQueueCreate(SEND_QUEUE_LENGTH, sizeof(outgoing_t));
    s_incoming.data = heap_caps_malloc(HA_MAX_MESSAGE_BYTES, MALLOC_CAP_SPIRAM);
    if (!s_outgoing || !s_incoming.data) {
        ESP_LOGE(TAG, "not enough memory, is PSRAM working?");
        abort();
    }
    config->open = on_open;
    config->send = on_send;
    config->close = on_close;
}

void link_configure(const char *websocket_url, const char *ca_cert)
{
    s_url = websocket_url;
    s_ca_cert = ca_cert;
    atomic_store(&s_error, "");
}

const char *link_error(void)
{
    return atomic_load(&s_error);
}

static void on_data(ha_client_t *client, const esp_websocket_event_data_t *event)
{
    if (event->op_code != OPCODE_TEXT && event->op_code != OPCODE_CONTINUATION) {
        return;
    }
    if (event->op_code == OPCODE_TEXT && event->payload_offset == 0) {
        s_incoming.length = 0;
        s_incoming.dropped = false;
    }
    size_t size = (size_t)event->data_len;
    if (s_incoming.length + size > HA_MAX_MESSAGE_BYTES) {
        s_incoming.dropped = true;
    } else {
        memcpy(s_incoming.data + s_incoming.length, event->data_ptr, size);
        s_incoming.length += size;
    }
    bool frame_done = event->payload_offset + event->data_len >= event->payload_len;
    if (!frame_done || !event->fin) {
        return;
    }
    if (s_incoming.dropped) {
        ha_client_dropped_message(client);
    } else if (s_incoming.length > 0) {
        ha_client_received(client, s_incoming.data, s_incoming.length);
    }
    s_incoming.length = 0;
}

static const char *describe(const esp_websocket_error_codes_t *error)
{
    uint32_t flags = (uint32_t)error->esp_tls_cert_verify_flags;
    if (flags == UINT32_MAX) {
        return "certificate check was aborted";
    }
    if (flags & MBEDTLS_X509_BADCERT_CN_MISMATCH) {
        return "certificate belongs to another address";
    }
    if (flags & MBEDTLS_X509_BADCERT_NOT_TRUSTED) {
        return "issuer of the certificate is unknown";
    }
    if (flags) {
        return "certificate is not valid";
    }
    switch (error->esp_tls_last_esp_err) {
    case ESP_ERR_ESP_TLS_CANNOT_RESOLVE_HOSTNAME:
        return "address not found";
    case ESP_ERR_ESP_TLS_CONNECTION_TIMEOUT:
    case ESP_ERR_ESP_TLS_FAILED_CONNECT_TO_HOST:
        return "server does not answer";
    case ESP_ERR_MBEDTLS_SSL_HANDSHAKE_FAILED:
        return "secure connection failed";
    default:
        break;
    }
    return error->esp_ws_handshake_status_code >= 400
               ? "server refused the connection, check the address"
               : "connection failed";
}

/* The library sets the error fields only for this error type. In WEBSOCKET_EVENT_ERROR they
 * are uninitialised, the event that ends the connection has the real values. */
static void note_error(const esp_websocket_event_data_t *event)
{
    if (event->error_handle.error_type != WEBSOCKET_ERROR_TYPE_TCP_TRANSPORT) {
        return;
    }
    atomic_store(&s_error, describe(&event->error_handle));
    ESP_LOGW(TAG, "%s (tls 0x%x, stack 0x%x, certificate 0x%x, http %d)", link_error(),
             event->error_handle.esp_tls_last_esp_err, event->error_handle.esp_tls_stack_err,
             event->error_handle.esp_tls_cert_verify_flags,
             event->error_handle.esp_ws_handshake_status_code);
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    ha_client_t *client = arg;
    const esp_websocket_event_data_t *event = data;
    switch (id) {
    case WEBSOCKET_EVENT_CONNECTED:
        atomic_store(&s_error, "");
        ha_client_opened(client);
        break;
    case WEBSOCKET_EVENT_DATA:
        on_data(client, event);
        break;
    case WEBSOCKET_EVENT_DISCONNECTED:
    case WEBSOCKET_EVENT_CLOSED:
        note_error(event);
        ha_client_closed(client);
        s_wake();
        break;
    case WEBSOCKET_EVENT_FINISH:
        ha_client_closed(client);
        s_wake();
        break;
    default:
        break;
    }
}

void link_stop(void)
{
    atomic_store(&s_want_close, false);
    if (s_socket) {
        esp_websocket_client_stop(s_socket);
        esp_websocket_client_destroy(s_socket);
        s_socket = NULL;
    }
    drop_outgoing();
}

static void open_socket(ha_client_t *client)
{
    link_stop();
    esp_websocket_client_config_t config = {
        .uri = s_url,
        .disable_auto_reconnect = true, /* The client has its own schedule. */
        .buffer_size = RECEIVE_CHUNK_BYTES,
        .task_stack = TASK_STACK_BYTES,
        .task_core_id_set = true,
        .task_core_id = 0,
        .network_timeout_ms = NETWORK_TIMEOUT_MS,
    };
    if (s_ca_cert[0]) {
        config.cert_pem = s_ca_cert;
    } else {
        config.crt_bundle_attach = esp_crt_bundle_attach;
    }
    s_socket = esp_websocket_client_init(&config);
    if (!s_socket ||
        esp_websocket_register_events(s_socket, WEBSOCKET_EVENT_ANY, on_event, client) !=
            ESP_OK ||
        esp_websocket_client_start(s_socket) != ESP_OK) {
        ESP_LOGE(TAG, "cannot start the WebSocket client");
        ha_client_closed(client);
    }
}

void link_poll(ha_client_t *client)
{
    if (atomic_exchange(&s_want_close, false)) {
        link_stop();
    }
    if (atomic_exchange(&s_want_open, false)) {
        open_socket(client);
    }
    outgoing_t message;
    while (xQueueReceive(s_outgoing, &message, 0) == pdTRUE) {
        if (s_socket && esp_websocket_client_is_connected(s_socket)) {
            esp_websocket_client_send_text(s_socket, message.text, (int)message.length,
                                           pdMS_TO_TICKS(SEND_TIMEOUT_MS));
        }
        free(message.text);
    }
}
