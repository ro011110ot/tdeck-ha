/* Frame of the user interface: status bar, pages, focus, dialogs. */
#include "ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ui_format.h"
#include "ui_private.h"

#define REFRESH_MS 30
#define TOAST_MS 4000
#define TARGET_BIT 0 /* User flag of objects that can be focused. */
#define MAX_PAGES 12

static ha_client_t *s_client;
static unsigned s_changes;

static lv_obj_t *s_title_target, *s_title;
static lv_obj_t *s_wifi, *s_link, *s_battery, *s_time;
static lv_obj_t *s_toast;
static lv_timer_t *s_toast_timer;
static lv_obj_t *s_veil;   /* Darkens values that are out of date. */
static lv_obj_t *s_notice; /* Text in the middle if there is nothing to show. */

/* The page of the view, then menu, details or a dialog on top of it. */
static struct {
    lv_obj_t *root;
    lv_obj_t *focus; /* Focused object, restored when the page is on top again. */
    void (*on_close)(void);
} s_pages[MAX_PAGES];
static int s_top;

static struct {
    char *entity;
    char *name;
    lv_obj_t *page, *value, *icon;
} s_details;

/* --- Building blocks --- */

lv_obj_t *ui_box(lv_obj_t *parent)
{
    lv_obj_t *box = lv_obj_create(parent);
    lv_obj_remove_style_all(box);
    lv_obj_set_scrollable(box, false);
    lv_obj_set_clickable(box, false);
    return box;
}

lv_obj_t *ui_label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, color, 0);
    lv_label_set_text(label, "");
    return label;
}

static void on_target_deleted(lv_event_t *event)
{
    for (int i = 0; i < MAX_PAGES; i++) {
        if (s_pages[i].focus == lv_event_get_target_obj(event)) {
            s_pages[i].focus = NULL;
        }
    }
}

lv_obj_t *ui_target(lv_obj_t *parent, int32_t width, int32_t height,
                    lv_event_cb_t callback, void *user_data)
{
    lv_obj_t *target = ui_box(parent);
    lv_obj_set_size(target, width, height);
    lv_obj_set_clickable(target, true);
    lv_obj_set_user_flag(target, TARGET_BIT, true);
    lv_obj_set_style_bg_opa(target, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(target, COLOR_SURFACE, 0);
    lv_obj_set_style_bg_color(target, COLOR_PRESSED, LV_STATE_PRESSED);
    lv_obj_set_style_radius(target, 8, 0);
    lv_obj_set_style_outline_width(target, 2, LV_STATE_FOCUS_KEY);
    lv_obj_set_style_outline_color(target, COLOR_FOCUS, LV_STATE_FOCUS_KEY);
    lv_obj_set_style_outline_opa(target, LV_OPA_COVER, LV_STATE_FOCUS_KEY);
    lv_obj_add_event_cb(target, callback, LV_EVENT_SHORT_CLICKED, user_data);
    lv_obj_add_event_cb(target, callback, LV_EVENT_LONG_PRESSED, user_data);
    lv_obj_add_event_cb(target, on_target_deleted, LV_EVENT_DELETE, NULL);
    return target;
}

bool ui_is_hold(lv_event_t *event)
{
    return lv_event_get_code(event) == LV_EVENT_LONG_PRESSED;
}

/* --- Focus --- */

void ui_set_focus(lv_obj_t *target)
{
    lv_obj_t *old = s_pages[s_top].focus;
    if (old && old != target) {
        lv_obj_set_state(old, LV_STATE_FOCUS_KEY, false);
    }
    s_pages[s_top].focus = target;
    if (target) {
        lv_obj_set_state(target, LV_STATE_FOCUS_KEY, true);
        lv_obj_scroll_to_view_recursive(target, LV_ANIM_OFF);
    }
}

typedef struct {
    lv_area_t from;
    ui_key_t direction;
    lv_obj_t *best;
    int32_t best_score;
} search_t;

static int32_t range_distance(int32_t a1, int32_t a2, int32_t b1, int32_t b2)
{
    return b1 > a2 ? b1 - a2 : a1 > b2 ? a1 - b2 : 0;
}

/* Finds the closest target in the wanted direction. */
static void search(search_t *state, lv_obj_t *obj)
{
    if (!obj || lv_obj_is_hidden(obj)) {
        return;
    }
    if (lv_obj_get_user_flag(obj, TARGET_BIT)) {
        lv_area_t to;
        lv_obj_get_coords(obj, &to);
        int32_t along, across;
        const lv_area_t *from = &state->from;
        if (state->direction == UI_KEY_UP || state->direction == UI_KEY_DOWN) {
            along = state->direction == UI_KEY_DOWN ? to.y1 - from->y2 : from->y1 - to.y2;
            across = range_distance(from->x1, from->x2, to.x1, to.x2);
        } else {
            along = state->direction == UI_KEY_RIGHT ? to.x1 - from->x2 : from->x1 - to.x2;
            across = range_distance(from->y1, from->y2, to.y1, to.y2);
            if (across > 0) {
                return; /* Left and right stay in the same line. */
            }
        }
        int32_t score = along * 4 + across;
        if (along >= 0 && (!state->best || score < state->best_score)) {
            state->best = obj;
            state->best_score = score;
        }
        return;
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); i++) {
        search(state, lv_obj_get_child(obj, (int32_t)i));
    }
}

static lv_obj_t *find_target(ui_key_t direction, const lv_area_t *from)
{
    search_t state = {.from = *from, .direction = direction};
    lv_obj_update_layout(lv_screen_active());
    search(&state, s_pages[s_top].root);
    if (s_top == 0) {
        search(&state, s_title_target);
    }
    return state.best;
}

static void move_focus(ui_key_t direction)
{
    lv_obj_t *current = s_pages[s_top].focus;
    lv_area_t from = {0, BAR_HEIGHT - 1, 0, BAR_HEIGHT - 1};
    if (current && !lv_obj_is_hidden(current)) {
        lv_obj_get_coords(current, &from);
    } else {
        direction = UI_KEY_DOWN; /* Start with the first target. */
    }
    lv_obj_t *next = find_target(direction, &from);
    if (next) {
        ui_set_focus(next);
    }
}

/* --- Pages --- */

static lv_obj_t *add_page_root(void)
{
    lv_obj_t *root = ui_box(lv_screen_active());
    lv_obj_set_pos(root, 0, BAR_HEIGHT);
    lv_obj_set_size(root, SCREEN_WIDTH, SCREEN_HEIGHT - BAR_HEIGHT);
    lv_obj_set_style_bg_color(root, COLOR_BACKGROUND, 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(root, GAP, 0);
    lv_obj_set_style_pad_gap(root, GAP, 0);
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_clickable(root, true);
    lv_obj_set_scrollable(root, true);
    lv_obj_set_scroll_dir(root, LV_DIR_VER);
    lv_obj_set_style_width(root, 3, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(root, 2, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(root, COLOR_DIM, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, LV_PART_SCROLLBAR);
    return root;
}

lv_obj_t *ui_push_page(void (*on_close)(void))
{
    if (s_top + 1 == MAX_PAGES) {
        return NULL;
    }
    s_top++;
    s_pages[s_top].root = add_page_root();
    s_pages[s_top].focus = NULL;
    s_pages[s_top].on_close = on_close;
    lv_obj_move_foreground(s_toast);
    return s_pages[s_top].root;
}

void ui_pop_page(void)
{
    if (s_top > 0) {
        /* Usually called by a child of this page, so do not delete it right now. */
        lv_obj_set_hidden(s_pages[s_top].root, true);
        lv_obj_delete_async(s_pages[s_top].root);
        if (s_details.page == s_pages[s_top].root) {
            s_details.page = NULL;
        }
        void (*on_close)(void) = s_pages[s_top].on_close;
        s_pages[s_top].root = s_pages[s_top].focus = NULL;
        s_top--;
        if (on_close) {
            on_close();
        }
    }
}

void ui_pop_all_pages(void)
{
    while (s_top > 0) {
        ui_pop_page();
    }
}

lv_obj_t *ui_top_page(void)
{
    return s_pages[s_top].root;
}

lv_obj_t *ui_add_text(lv_obj_t *page, const char *text, lv_color_t color)
{
    lv_obj_t *label = ui_label(page, &font_text_14, color);
    lv_obj_set_width(label, FULL_WIDTH);
    lv_label_set_text(label, text);
    return label;
}

lv_obj_t *ui_add_heading(lv_obj_t *page, const char *text)
{
    return ui_add_text(page, text, COLOR_DIM);
}

lv_obj_t *ui_add_row(lv_obj_t *page, const char *icon, const char *text,
                     lv_event_cb_t callback, void *user_data)
{
    lv_obj_t *row = ui_target(page, FULL_WIDTH, 36, callback, user_data);
    lv_obj_t *symbol = ui_label(row, &font_icon_16, COLOR_DIM);
    lv_label_set_text(symbol, ui_icon(icon));
    lv_obj_align(symbol, LV_ALIGN_LEFT_MID, 8, 0);
    lv_obj_t *label = ui_label(row, &font_text_14, COLOR_TEXT);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_size(label, FULL_WIDTH - 40, lv_font_get_line_height(&font_text_14));
    lv_label_set_text(label, text);
    lv_obj_align(label, LV_ALIGN_LEFT_MID, 32, 0);
    return row;
}

/* --- Messages --- */

static void hide_toast(lv_timer_t *timer)
{
    lv_timer_pause(timer);
    lv_obj_set_hidden(s_toast, true);
}

void ui_show_message(const char *text)
{
    lv_label_set_text(s_toast, text);
    lv_obj_set_hidden(s_toast, false);
    lv_obj_move_foreground(s_toast);
    lv_timer_reset(s_toast_timer);
    lv_timer_resume(s_toast_timer);
}

/* --- Confirmation --- */

static struct {
    const ha_action_t *action; /* NULL: toggle the entity. */
    char *entity;
    void (*confirmed)(void); /* If set, this runs instead of the action. */
    bool expired; /* The view with the action is gone. */
} s_question;

static void run_now(const ha_action_t *action, const char *entity)
{
    if (!action || action->type == HA_ACTION_TOGGLE) {
        ha_client_toggle(s_client, entity);
    } else {
        ha_client_perform(s_client, action);
    }
}

static void on_answer(lv_event_t *event)
{
    if (ui_is_hold(event)) {
        return;
    }
    bool accepted = lv_event_get_user_data(event) != NULL;
    ui_pop_page();
    if (!accepted) {
        return;
    }
    if (s_question.confirmed) {
        s_question.confirmed();
    } else if (s_question.expired || (s_question.action && ui_view_is_outdated())) {
        ui_show_message("The dashboard changed, please try again");
    } else {
        run_now(s_question.action, s_question.entity);
    }
}

static void ask(const char *text, const ha_action_t *action, const char *entity)
{
    lv_obj_t *page = ui_push_page(NULL);
    if (!page) {
        return;
    }
    free(s_question.entity);
    s_question.entity = entity ? strdup(entity) : NULL;
    s_question.action = action;
    s_question.confirmed = NULL;
    s_question.expired = false;
    lv_obj_t *label = ui_label(page, &font_text_14, COLOR_TEXT);
    lv_obj_set_width(label, FULL_WIDTH);
    lv_obj_set_style_pad_ver(label, 16, 0);
    lv_label_set_text(label, text);
    /* The safe answer comes first and gets the focus. */
    ui_set_focus(ui_add_row(page, "close", "Cancel", on_answer, NULL));
    ui_add_row(page, "check", "Confirm", on_answer, &s_question);
}

void ui_ask(const char *text, void (*confirmed)(void))
{
    ask(text, NULL, NULL);
    s_question.confirmed = confirmed;
}

void ui_run_toggle(const char *entity_id, const char *name)
{
    if (!ha_can_toggle(entity_id)) {
        ui_show_details(entity_id, name);
    } else if (ha_id_has_domain(entity_id, "lock")) {
        char text[128];
        const ha_entity_t *lock = ha_entities_find(&s_client->entities, entity_id);
        bool locked = lock && strcmp(lock->state, "locked") == 0;
        snprintf(text, sizeof(text), "%s %s?", locked ? "Unlock" : "Lock", name);
        ask(text, NULL, entity_id);
    } else {
        run_now(NULL, entity_id);
    }
}

static void navigate(const char *path)
{
    /* "/dashboard/view" or "view" within the same dashboard. */
    const char *view = path ? strrchr(path, '/') : NULL;
    view = view ? view + 1 : path;
    for (size_t i = 0; view && i < s_client->dashboard.count; i++) {
        const char *candidate = s_client->dashboard.views[i].path;
        if (candidate && strcmp(candidate, view) == 0) {
            ha_client_select_view(s_client, i);
            return;
        }
    }
    ui_show_message("This link cannot be opened on the T-Deck");
}

void ui_run_action(const ha_action_t *action, const char *entity_id, const char *name)
{
    switch (action->type) {
    case HA_ACTION_MORE_INFO:
        ui_show_details(entity_id, name);
        return;
    case HA_ACTION_NAVIGATE:
        navigate(action->path);
        return;
    case HA_ACTION_UNSUPPORTED:
        ui_show_message("This action is not available on the T-Deck");
        return;
    case HA_ACTION_DEFAULT:
    case HA_ACTION_NONE:
        return;
    case HA_ACTION_TOGGLE:
    case HA_ACTION_PERFORM:
        break;
    }
    if (action->confirm) {
        char text[160];
        snprintf(text, sizeof(text), "%s",
                 action->confirm_text ? action->confirm_text : "Run this action?");
        ask(text, action, entity_id);
    } else if (action->type == HA_ACTION_TOGGLE) {
        ui_run_toggle(entity_id, name);
    } else {
        run_now(action, entity_id);
    }
}

/* --- Details --- */

static void on_details_toggle(lv_event_t *event)
{
    if (!ui_is_hold(event)) {
        ui_run_toggle(s_details.entity, s_details.name);
    }
}

static void update_details(void)
{
    if (!s_details.page) {
        return;
    }
    char text[96];
    const ha_entity_t *entity = ha_entities_find(&s_client->entities, s_details.entity);
    ui_state_text(entity, text, sizeof(text));
    lv_label_set_text(s_details.value, text);
    lv_label_set_text(s_details.icon,
                      ui_icon(ui_entity_icon(entity, s_details.entity)));
    lv_obj_set_style_text_color(s_details.icon,
                                ui_is_active(entity) ? COLOR_ACTIVE : COLOR_DIM, 0);
}

static void on_back(lv_event_t *event)
{
    if (!ui_is_hold(event)) {
        ui_pop_page();
    }
}

void ui_show_details(const char *entity_id, const char *name)
{
    if (!entity_id) {
        return;
    }
    char *copy = strdup(entity_id);
    const ha_entity_t *entity = ha_entities_find(&s_client->entities, entity_id);
    lv_obj_t *page = ui_push_page(NULL);
    if (!page || !copy) {
        free(copy);
        return;
    }
    free(s_details.entity);
    s_details.entity = copy;
    name = strdup(name ? name : ui_entity_name(entity, copy));
    free(s_details.name);
    s_details.name = (char *)name;
    s_details.page = page;
    ui_add_heading(page, name ? name : copy);
    lv_obj_t *box = ui_box(page);
    lv_obj_set_size(box, FULL_WIDTH, 44);
    s_details.icon = ui_label(box, &font_icon_24, COLOR_DIM);
    lv_obj_align(s_details.icon, LV_ALIGN_LEFT_MID, 8, 0);
    s_details.value = ui_label(box, &font_text_20, COLOR_TEXT);
    lv_obj_align(s_details.value, LV_ALIGN_LEFT_MID, 44, 0);
    lv_obj_t *first = NULL;
    if (ha_can_toggle(copy)) {
        first = ui_add_row(page, "power", "Toggle", on_details_toggle, NULL);
    }
    lv_obj_t *back = ui_add_row(page, "arrow-left", "Back", on_back, NULL);
    ui_set_focus(first ? first : back);
    lv_obj_t *id = ui_label(page, &font_text_12, COLOR_DIM);
    lv_obj_set_width(id, FULL_WIDTH);
    lv_label_set_text(id, copy);
    update_details();
}

/* --- Menu --- */

static void on_menu_view(lv_event_t *event)
{
    if (!ui_is_hold(event)) {
        ui_pop_all_pages();
        ha_client_select_view(s_client, (size_t)(uintptr_t)lv_event_get_user_data(event));
    }
}

static void on_menu_dashboard(lv_event_t *event)
{
    size_t index = (size_t)(uintptr_t)lv_event_get_user_data(event);
    if (!ui_is_hold(event) && index < s_client->dashboard_count) {
        ui_pop_all_pages();
        ha_client_select_dashboard(s_client, s_client->dashboards[index].url_path);
    }
}

static void on_menu_settings(lv_event_t *event)
{
    if (!ui_is_hold(event)) {
        ui_pop_page();
        ui_setup_open_settings();
    }
}

static bool same_path(const char *a, const char *b)
{
    return a == b || (a && b && strcmp(a, b) == 0);
}

static void open_menu(void)
{
    if (s_top > 0) {
        return;
    }
    lv_obj_t *page = ui_push_page(NULL);
    lv_obj_t *current = NULL;
    if (s_client->dashboard.count > 0) {
        ui_add_heading(page, s_client->area_view ? "Areas" : "Views");
    }
    for (size_t i = 0; i < s_client->dashboard.count; i++) {
        bool shown = i == s_client->view_index;
        lv_obj_t *row = ui_add_row(page, shown ? "check" : "chevron-right",
                                     s_client->dashboard.views[i].title, on_menu_view,
                                     (void *)(uintptr_t)i);
        current = shown ? row : current;
    }
    ui_add_heading(page, "Dashboards");
    for (size_t i = 0; i < s_client->dashboard_count; i++) {
        const ha_dashboard_info_t *info = &s_client->dashboards[i];
        bool shown = same_path(info->url_path, s_client->url_path);
        lv_obj_t *row = ui_add_row(page, shown ? "check" : "chevron-right", info->title,
                                     on_menu_dashboard, (void *)(uintptr_t)i);
        current = current ? current : shown ? row : NULL;
    }
    ui_add_heading(page, "Device");
    ui_add_row(page, "cog", "Settings", on_menu_settings, NULL);
    ui_set_focus(current);
}

static void on_title(lv_event_t *event)
{
    if (ui_is_hold(event)) {
        return;
    }
    if (s_top > 0) {
        ui_pop_page();
    } else {
        open_menu();
    }
}

/* --- Status bar --- */

static void change_view(int step)
{
    size_t count = s_client->dashboard.count;
    if (s_top == 0 && count > 1) {
        ha_client_select_view(s_client,
                              (s_client->view_index + count + (size_t)step) % count);
    }
}

static void on_gesture(lv_event_t *event)
{
    LV_UNUSED(event);
    lv_dir_t direction = lv_indev_get_gesture_dir(lv_indev_active());
    if (direction == LV_DIR_LEFT) {
        change_view(1);
    } else if (direction == LV_DIR_RIGHT) {
        change_view(-1);
    }
}

static void create_status_bar(lv_obj_t *screen)
{
    lv_obj_t *bar = ui_box(screen);
    lv_obj_set_size(bar, SCREEN_WIDTH, BAR_HEIGHT);
    s_title_target = ui_target(bar, 214, BAR_HEIGHT - 2, on_title, NULL);
    lv_obj_set_pos(s_title_target, 2, 1);
    lv_obj_set_style_bg_opa(s_title_target, LV_OPA_TRANSP, 0);
    lv_obj_set_style_radius(s_title_target, 4, 0);
    lv_obj_t *menu = ui_label(s_title_target, &font_icon_16, COLOR_DIM);
    lv_label_set_text(menu, ui_icon("menu"));
    lv_obj_align(menu, LV_ALIGN_LEFT_MID, 4, 0);
    s_title = ui_label(s_title_target, &font_text_14, COLOR_TEXT);
    lv_label_set_long_mode(s_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_size(s_title, 184, lv_font_get_line_height(&font_text_14));
    lv_obj_align(s_title, LV_ALIGN_LEFT_MID, 26, 0);

    s_time = ui_label(bar, &font_text_12, COLOR_TEXT);
    lv_obj_align(s_time, LV_ALIGN_RIGHT_MID, -4, 0);
    s_battery = ui_label(bar, &font_icon_16, COLOR_DIM);
    lv_obj_align(s_battery, LV_ALIGN_RIGHT_MID, -42, 0);
    s_link = ui_label(bar, &font_icon_16, COLOR_DIM);
    lv_obj_align(s_link, LV_ALIGN_RIGHT_MID, -62, 0);
    s_wifi = ui_label(bar, &font_icon_16, COLOR_DIM);
    lv_obj_align(s_wifi, LV_ALIGN_RIGHT_MID, -82, 0);
}

void ui_set_status(const ui_status_t *status)
{
    lv_label_set_text(s_wifi, ui_icon(status->wifi_connected ? "wifi" : "wifi-off"));
    lv_obj_set_style_text_color(s_wifi, status->wifi_connected ? COLOR_DIM : COLOR_ERROR,
                                0);
    bool low = status->battery_percent >= 0 && status->battery_percent < 15;
    lv_label_set_text(s_battery, ui_icon(status->usb_power              ? "battery-charging"
                                         : status->battery_percent < 0 ? "battery-outline"
                                         : low                         ? "battery-low"
                                                                       : "battery"));
    lv_obj_set_style_text_color(s_battery, low ? COLOR_ERROR : COLOR_DIM, 0);
    lv_label_set_text(s_time, status->time);
}

/* --- Reaction to changes --- */

static const char *notice_text(void)
{
    const ha_view_t *view = ha_client_view(s_client);
    if (!ui_setup_is_done()) {
        return "This device is not set up yet.\n\n"
               "Open the menu and choose Settings.";
    }
    switch (s_client->state) {
    case HA_BAD_TOKEN:
        return "Home Assistant rejected the access token.\n\n"
               "Create a new token and enter it under Settings.";
    case HA_OFFLINE:
    case HA_CONNECTING:
    case HA_AUTHENTICATING:
        return view ? NULL : "Connecting to Home Assistant...";
    case HA_ONLINE:
        break;
    }
    if (s_client->loading) {
        return view ? NULL : "Loading dashboard...";
    }
    return !view               ? "This dashboard cannot be shown"
           : view->count == 0 ? "This view is empty"
                              : NULL;
}

static void update_frame(void)
{
    const ha_view_t *view = ha_client_view(s_client);
    lv_label_set_text(s_title, view ? view->title : "Home Assistant");
    bool online = s_client->state == HA_ONLINE;
    /* A connection without TLS must be visible at any time. */
    bool safe = ui_setup_is_encrypted();
    lv_label_set_text(s_link, ui_icon(!online ? "lan-disconnect"
                                      : safe  ? "home-assistant"
                                              : "lock-open"));
    lv_obj_set_style_text_color(s_link,
                                !online ? COLOR_ERROR
                                : safe  ? COLOR_GOOD
                                        : COLOR_WARNING,
                                0);
    /* Old values stay readable, but must not look current. */
    lv_obj_set_hidden(s_veil, !s_client->stale || !view);
    const char *notice = notice_text();
    lv_label_set_text(s_notice, notice ? notice : "");
    lv_obj_set_hidden(s_notice, notice == NULL);
    /* After a rejected token nothing on the page is of use. */
    lv_obj_set_hidden(s_pages[0].root, s_client->state == HA_BAD_TOKEN);
}

bool ui_view_is_outdated(void)
{
    return s_changes & HA_CHANGED_VIEW;
}

static void refresh(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    unsigned changes = s_changes;
    s_changes = 0;
    if (changes & HA_CHANGED_VIEW) {
        if (s_question.action) {
            s_question.action = NULL;
            s_question.expired = true;
        }
        ui_view_build(s_pages[0].root, s_client);
        lv_obj_scroll_to_y(s_pages[0].root, 0, LV_ANIM_OFF);
    } else if (changes & HA_CHANGED_ENTITIES) {
        ui_view_update(s_client);
    }
    if (changes & HA_CHANGED_ENTITIES) {
        update_details();
    }
    if (changes) {
        ui_setup_update();
        update_frame();
    }
    if (changes & HA_CHANGED_MESSAGE) {
        ui_show_message(s_client->message);
    }
}

void ui_client_changed(unsigned what)
{
    s_changes |= what;
}

void ui_key(ui_key_t key)
{
    lv_obj_t *focus = s_pages[s_top].focus;
    switch (key) {
    case UI_KEY_UP:
    case UI_KEY_DOWN:
    case UI_KEY_LEFT:
    case UI_KEY_RIGHT:
        move_focus(key);
        break;
    case UI_KEY_ENTER:
    case UI_KEY_HOLD:
        if (focus && !lv_obj_is_hidden(focus)) {
            lv_obj_send_event(focus,
                              key == UI_KEY_ENTER ? LV_EVENT_SHORT_CLICKED
                                                  : LV_EVENT_LONG_PRESSED,
                              NULL);
        }
        break;
    case UI_KEY_BACK:
        ui_pop_page();
        break;
    case UI_KEY_MENU:
        open_menu();
        break;
    case UI_KEY_NEXT_VIEW:
        change_view(1);
        break;
    case UI_KEY_PREVIOUS_VIEW:
        change_view(-1);
        break;
    }
}

void ui_character(char character)
{
    static const struct {
        char character;
        ui_key_t key;
    } keys[] = {
        {'\r', UI_KEY_ENTER}, {'\n', UI_KEY_ENTER},     {'\b', UI_KEY_BACK},
        {'m', UI_KEY_MENU},   {'n', UI_KEY_NEXT_VIEW}, {'p', UI_KEY_PREVIOUS_VIEW},
        {'h', UI_KEY_HOLD},
    };
    if (ui_setup_character(character)) {
        return;
    }
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        if (keys[i].character == character) {
            ui_key(keys[i].key);
        }
    }
}

void ui_create(ha_client_t *client, const ui_platform_t *platform,
               const config_t *config)
{
    s_client = client;
    lv_obj_t *screen = lv_screen_active();
    lv_obj_set_style_bg_color(screen, COLOR_BACKGROUND, 0);
    lv_obj_set_scrollable(screen, false);
    lv_obj_add_event_cb(screen, on_gesture, LV_EVENT_GESTURE, NULL);
    create_status_bar(screen);
    s_pages[0].root = add_page_root();
    s_veil = ui_box(screen);
    lv_obj_set_pos(s_veil, 0, BAR_HEIGHT);
    lv_obj_set_size(s_veil, SCREEN_WIDTH, SCREEN_HEIGHT - BAR_HEIGHT);
    lv_obj_set_style_bg_color(s_veil, COLOR_BACKGROUND, 0);
    lv_obj_set_style_bg_opa(s_veil, LV_OPA_60, 0);
    s_notice = ui_label(screen, &font_text_14, COLOR_DIM);
    lv_obj_set_width(s_notice, FULL_WIDTH - 20);
    lv_obj_set_style_text_align(s_notice, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_notice, LV_ALIGN_CENTER, 0, BAR_HEIGHT / 2);
    s_toast = ui_label(screen, &font_text_14, COLOR_TEXT);
    lv_obj_set_width(s_toast, FULL_WIDTH);
    lv_obj_set_style_bg_color(s_toast, COLOR_PRESSED, 0);
    lv_obj_set_style_bg_opa(s_toast, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_toast, 8, 0);
    lv_obj_set_style_pad_all(s_toast, 8, 0);
    lv_obj_align(s_toast, LV_ALIGN_BOTTOM_MID, 0, -GAP);
    lv_obj_set_hidden(s_toast, true);
    s_toast_timer = lv_timer_create(hide_toast, TOAST_MS, NULL);
    lv_timer_pause(s_toast_timer);
    ui_set_status(&(ui_status_t){.battery_percent = -1});
    ui_setup_create(client, platform, config);
    update_frame();
    lv_timer_create(refresh, REFRESH_MS, NULL);
}
