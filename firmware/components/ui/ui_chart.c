/* Line charts of sensor history. Each chart loads and refreshes its own data. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "ui_format.h"
#include "ui_private.h"

#define TICK_MS 1000
#define RELOAD_MS (5 * 60 * 1000) /* Home Assistant adds one value per 5 minutes. */
#define STEPS 1000
#define CLOCK_IS_SET_AFTER 1700000000

static const uint32_t s_colors[HA_HISTORY_LINES] = {0x4DA3FF, 0xFFC247, 0x4CC38A,
                                                    0xFF6B6B};

/* The index is also the slot of the history in the client. */
static struct {
    lv_obj_t *chart; /* NULL: free. */
    lv_obj_t *top, *bottom, *note; /* NULL in small charts. */
    char *ids[HA_HISTORY_LINES];
    size_t count;
    unsigned hours;
    uint32_t loaded_at;
} s_charts[HA_MAX_HISTORIES];

static ha_client_t *s_client;

static void draw(size_t slot)
{
    const ha_history_t *history = s_client->histories[slot];
    lv_obj_t *chart = s_charts[slot].chart;
    if (history && history->loading) {
        return; /* Keep the old lines until the new ones are here. */
    }
    float low = INFINITY, high = -INFINITY;
    for (size_t line = 0; history && line < history->lines; line++) {
        for (size_t i = 0; i < history->points; i++) {
            float value = history->values[line][i];
            low = value < low ? value : low; /* Comparisons with NAN are false. */
            high = value > high ? value : high;
        }
    }
    bool found = low <= high;
    if (s_charts[slot].note) {
        lv_obj_set_hidden(s_charts[slot].note, found);
        lv_label_set_text(s_charts[slot].note, history && history->done
                                                   ? tr("No history available")
                                                   : tr("Loading history..."));
    }
    if (!found) {
        return;
    }
    if (s_charts[slot].top) {
        char text[16];
        ui_number_text(high, text, sizeof(text));
        lv_label_set_text(s_charts[slot].top, text);
        ui_number_text(low, text, sizeof(text));
        lv_label_set_text(s_charts[slot].bottom, text);
    }
    float span = high - low;
    lv_chart_set_point_count(chart, (uint32_t)history->points);
    lv_chart_series_t *series = lv_chart_get_series_next(chart, NULL);
    for (size_t line = 0; line < history->lines; line++) {
        if (!series) {
            series = lv_chart_add_series(chart, ui_chart_color(line),
                                         LV_CHART_AXIS_PRIMARY_Y);
        }
        if (!series) {
            return;
        }
        for (size_t i = 0; i < history->points; i++) {
            float value = history->values[line][i];
            int32_t height = LV_CHART_POINT_NONE;
            if (!isnan(value)) {
                height = span > 0 ? (int32_t)((value - low) / span * STEPS) : STEPS / 2;
            }
            lv_chart_set_series_value_by_id(chart, series, (uint32_t)i, height);
        }
        series = lv_chart_get_series_next(chart, series);
    }
    lv_chart_refresh(chart);
}

static void load_if_needed(size_t slot)
{
    const ha_history_t *history = s_client->histories[slot];
    int64_t now = time(NULL);
    if (s_client->state != HA_ONLINE || now < CLOCK_IS_SET_AFTER ||
        (history && history->loading) ||
        (history && history->done && lv_tick_elaps(s_charts[slot].loaded_at) < RELOAD_MS)) {
        return;
    }
    s_charts[slot].loaded_at = lv_tick_get();
    ha_client_load_history(s_client, slot, s_charts[slot].ids, s_charts[slot].count,
                           s_charts[slot].hours, now);
}

static void tick(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    for (size_t slot = 0; slot < HA_MAX_HISTORIES; slot++) {
        if (s_charts[slot].chart) {
            load_if_needed(slot);
        }
    }
}

void ui_charts_update(void)
{
    for (size_t slot = 0; slot < HA_MAX_HISTORIES; slot++) {
        if (s_charts[slot].chart) {
            draw(slot);
        }
    }
}

static void on_deleted(lv_event_t *event)
{
    size_t slot = (size_t)(uintptr_t)lv_event_get_user_data(event);
    for (size_t i = 0; i < HA_HISTORY_LINES; i++) {
        free(s_charts[slot].ids[i]);
    }
    memset(&s_charts[slot], 0, sizeof(s_charts[slot]));
    ha_client_drop_history(s_client, slot);
}

lv_color_t ui_chart_color(size_t line)
{
    return line < HA_HISTORY_LINES ? lv_color_hex(s_colors[line]) : COLOR_DIM;
}

const char *ui_chart_id(const lv_obj_t *chart, size_t line)
{
    for (size_t slot = 0; chart && slot < HA_MAX_HISTORIES; slot++) {
        if (s_charts[slot].chart == chart && line < s_charts[slot].count) {
            return s_charts[slot].ids[line];
        }
    }
    return NULL;
}

lv_obj_t *ui_add_chart(lv_obj_t *parent, char *const *ids, size_t count, unsigned hours,
                       bool small)
{
    size_t slot = 0;
    while (slot < HA_MAX_HISTORIES && s_charts[slot].chart) {
        slot++;
    }
    if (slot == HA_MAX_HISTORIES || count == 0) {
        return NULL;
    }
    lv_obj_t *chart = lv_chart_create(parent);
    lv_obj_remove_style_all(chart);
    lv_obj_set_clickable(chart, false);
    lv_obj_set_style_line_width(chart, small ? 1 : 2, LV_PART_ITEMS);
    lv_chart_set_type(chart, LV_CHART_TYPE_LINE);
    lv_chart_set_axis_range(chart, LV_CHART_AXIS_PRIMARY_Y, 0, STEPS);
    lv_chart_set_div_line_count(chart, 0, 0);
    if (!small) {
        lv_obj_set_style_bg_color(chart, COLOR_SURFACE, 0);
        lv_obj_set_style_bg_opa(chart, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(chart, 8, 0);
        lv_obj_set_style_pad_all(chart, 6, 0);
        lv_obj_set_style_line_color(chart, COLOR_PRESSED, LV_PART_MAIN);
        lv_obj_set_style_line_width(chart, 1, LV_PART_MAIN);
        lv_chart_set_div_line_count(chart, 3, 5);
        s_charts[slot].top = ui_label(chart, &font_text_12, COLOR_TEXT);
        lv_obj_align(s_charts[slot].top, LV_ALIGN_TOP_LEFT, 0, 0);
        s_charts[slot].bottom = ui_label(chart, &font_text_12, COLOR_TEXT);
        lv_obj_align(s_charts[slot].bottom, LV_ALIGN_BOTTOM_LEFT, 0, 0);
        s_charts[slot].note = ui_label(chart, &font_text_14, COLOR_DIM);
        lv_obj_center(s_charts[slot].note);
    }
    s_charts[slot].chart = chart;
    s_charts[slot].hours = hours;
    s_charts[slot].count = count < HA_HISTORY_LINES ? count : HA_HISTORY_LINES;
    for (size_t i = 0; i < s_charts[slot].count; i++) {
        s_charts[slot].ids[i] = strdup(ids[i]);
        if (!s_charts[slot].ids[i]) {
            s_charts[slot].count = i;
        }
    }
    lv_obj_add_event_cb(chart, on_deleted, LV_EVENT_DELETE, (void *)(uintptr_t)slot);
    load_if_needed(slot);
    draw(slot);
    return chart;
}

void ui_charts_create(ha_client_t *client)
{
    s_client = client;
    lv_timer_create(tick, TICK_MS, NULL);
}
