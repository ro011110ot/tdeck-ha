/* Replacement for dashboards that only the browser can compute: one view per area. */
#include "ha_dashboard.h"
#include "ha_util.h"

static const char *text(const cJSON *object, const char *key)
{
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(object, key));
}

static bool is_useful(const char *id)
{
    static const char *const domains[] = {
        "light", "switch", "climate", "cover", "fan", "lock", "media_player", "vacuum",
        "scene", "script", "sensor", "binary_sensor", "input_boolean", "input_datetime",
        "humidifier", "valve"};
    for (size_t i = 0; i < sizeof(domains) / sizeof(domains[0]); i++) {
        if (ha_id_has_domain(id, domains[i])) {
            return true;
        }
    }
    return false;
}

/* The area of the entity itself wins over the area of its device. */
static const char *area_of(const cJSON *entity, const cJSON *devices)
{
    const char *area = text(entity, "ai");
    const char *device_id = text(entity, "di");
    if (area || !device_id) {
        return area;
    }
    const cJSON *device;
    cJSON_ArrayForEach(device, devices) {
        const char *id = text(device, "id");
        if (id && strcmp(id, device_id) == 0) {
            return text(device, "area_id");
        }
    }
    return NULL;
}

bool ha_areas_build(ha_dashboard_t *dashboard, const cJSON *areas, const cJSON *entities,
                    const cJSON *devices)
{
    const cJSON *area;
    cJSON_ArrayForEach(area, areas) {
        const char *id = text(area, "area_id");
        const char *name = text(area, "name");
        if (id) {
            ha_dashboard_add_view(dashboard, name ? name : id, id);
        }
    }
    const cJSON *entity;
    cJSON_ArrayForEach(entity, cJSON_GetObjectItemCaseSensitive(entities, "entities")) {
        const char *id = text(entity, "ei");
        /* Skip hidden entities as well as configuration and diagnostic ones. */
        if (!id || !is_useful(id) || cJSON_HasObjectItem(entity, "hb") ||
            cJSON_HasObjectItem(entity, "ec")) {
            continue;
        }
        const char *area_id = area_of(entity, devices);
        for (size_t v = 0; area_id && v < dashboard->count; v++) {
            if (strcmp(dashboard->views[v].path, area_id) == 0) {
                ha_view_add_item(&dashboard->views[v], HA_ITEM_TILE, id);
                break;
            }
        }
    }
    return dashboard->count > 0;
}
