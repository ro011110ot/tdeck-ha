#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_netif_ip_addr.h"
#include "mdns.h"
#include "net.h"

#define QUERY_MS 3000
#define MAX_RESULTS 4

static const char *text_record(const mdns_result_t *result, const char *key)
{
    for (size_t i = 0; i < result->txt_count; i++) {
        const mdns_txt_item_t *item = &result->txt[i];
        if (item->key && item->value && item->value[0] && strcmp(item->key, key) == 0) {
            return item->value;
        }
    }
    return NULL;
}

void discovery_run(void (*found)(const char *url))
{
    if (mdns_init() != ESP_OK) {
        return;
    }
    mdns_result_t *results = NULL;
    mdns_query_ptr("_home-assistant", "_tcp", QUERY_MS, MAX_RESULTS, &results);
    for (const mdns_result_t *result = results; result; result = result->next) {
        const char *url = text_record(result, "internal_url");
        url = url ? url : text_record(result, "base_url");
        if (url) {
            found(url);
            continue;
        }
        for (const mdns_ip_addr_t *address = result->addr; address;
             address = address->next) {
            if (address->addr.type == ESP_IPADDR_TYPE_V4) {
                char text[64];
                snprintf(text, sizeof(text), "http://" IPSTR ":%u",
                         IP2STR(&address->addr.u_addr.ip4), result->port);
                found(text);
                break;
            }
        }
    }
    mdns_query_results_free(results);
    mdns_free();
}
