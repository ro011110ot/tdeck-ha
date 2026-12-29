/* Maintenance area: PIN, overview, actions with confirmation, progress. */
#include <stdio.h>
#include <string.h>

#include "ui_format.h"
#include "ui_private.h"

#define TIMER_MS 250
#define FREE_ATTEMPTS 3
#define MAX_DELAY_MS 3600000u
/* The simulator uses shorter times. */
#ifndef UI_PIN_DELAY_MS
#define UI_PIN_DELAY_MS 30000u /* After the third wrong PIN, then doubled each time. */
#endif
#ifndef UI_LOCK_AFTER_MS
#define UI_LOCK_AFTER_MS 120000u /* Without any input. */
#endif

typedef enum { PAGE_MAIN, PAGE_UPDATES, PAGE_REPAIRS, PAGE_ERRORS, PAGE_APPS, PAGE_COUNT } page_t;

static ha_client_t *s_client;
static const ui_platform_t *s_platform;
static struct {
    lv_obj_t *root;
    bool outdated;
} s_pages[PAGE_COUNT];
static struct {
    lv_obj_t *page, *icon, *status, *time, *close;
} s_progress;
/* The job that waits for the confirmation. */
static struct {
    ha_job_t job;
    char argument[sizeof(((ha_maintenance_t *)0)->argument)];
} s_wanted;

/* --- PIN --- */

typedef enum { PIN_ENTER, PIN_NEW, PIN_REPEAT } pin_mode_t;

static struct {
    lv_obj_t *page, *title, *dots, *status;
    pin_mode_t mode;
    char text[sizeof(((config_t *)0)->pin)];
    char first[sizeof(((config_t *)0)->pin)];
    void (*next)(void);
} s_pin;
static int s_failures;
static uint32_t s_locked_at;

static uint32_t pin_delay(void)
{
    if (s_failures < FREE_ATTEMPTS) {
        return 0;
    }
    int doubled = s_failures - FREE_ATTEMPTS;
    uint32_t delay = doubled > 10 ? MAX_DELAY_MS : UI_PIN_DELAY_MS << doubled;
    return delay > MAX_DELAY_MS ? MAX_DELAY_MS : delay;
}

/* Time until the next attempt. */
static uint32_t pin_wait(void)
{
    uint32_t delay = pin_delay(), elapsed = lv_tick_elaps(s_locked_at);
    return elapsed < delay ? delay - elapsed : 0;
}

void ui_set_pin_failures(int count)
{
    s_failures = count < 0 ? 0 : count;
    s_locked_at = lv_tick_get();
}

static void set_failures(int count)
{
    if (count != s_failures) {
        ui_set_pin_failures(count);
        s_platform->save_pin_failures(count);
    }
}

static void show_pin(const char *status)
{
    static const char *const titles[] = {N_("Enter the PIN"),
                                         N_("New PIN, 4 to 8 digits"),
                                         N_("Repeat the new PIN")};
    char dots[2 * sizeof(s_pin.text)] = "";
    for (size_t i = 0; s_pin.text[i]; i++) {
        strcat(dots, "* ");
    }
    lv_label_set_text(s_pin.title, tr(titles[s_pin.mode]));
    lv_label_set_text(s_pin.dots, dots[0] ? dots : "-");
    lv_label_set_text(s_pin.status, status);
}

static void show_pin_wait(void)
{
    uint32_t wait = pin_wait();
    if (wait) {
        char text[48];
        snprintf(text, sizeof(text), tr("Wrong. Wait %d s"), (int)((wait + 999) / 1000));
        if (strcmp(text, lv_label_get_text(s_pin.status)) != 0) {
            show_pin(text);
        }
    } else if (s_failures >= FREE_ATTEMPTS && lv_label_get_text(s_pin.status)[0]) {
        show_pin("");
    }
}

static void on_pin_closed(void)
{
    s_pin.page = NULL;
    memset(s_pin.text, 0, sizeof(s_pin.text));
    memset(s_pin.first, 0, sizeof(s_pin.first));
}

static void finish_pin(void)
{
    void (*next)(void) = s_pin.next;
    ui_pop_page();
    next();
}

static void submit_pin(void)
{
    const config_t *config = ui_setup_config();
    const char *status = "";
    if (s_pin.mode == PIN_ENTER) {
        if (pin_wait()) {
            return;
        }
        if (strcmp(s_pin.text, config->pin) == 0) {
            set_failures(0);
            finish_pin();
            return;
        }
        set_failures(s_failures + 1);
        status = tr("Wrong PIN");
    } else if (s_pin.mode == PIN_NEW) {
        if (strlen(s_pin.text) >= 4) {
            strcpy(s_pin.first, s_pin.text);
            s_pin.mode = PIN_REPEAT;
        } else {
            status = tr("needs 4 to 8 digits");
        }
    } else if (strcmp(s_pin.first, s_pin.text) == 0) {
        ui_setup_save_maintenance(true, s_pin.text);
        set_failures(0);
        finish_pin();
        return;
    } else {
        s_pin.mode = PIN_NEW;
        status = tr("The PINs are different");
    }
    memset(s_pin.text, 0, sizeof(s_pin.text));
    show_pin(status);
    show_pin_wait();
}

bool ui_maintenance_character(char character)
{
    if (!s_pin.page || ui_top_page() != s_pin.page) {
        return false;
    }
    size_t length = strlen(s_pin.text);
    if (character == '\r' || character == '\n') {
        submit_pin();
    } else if (character == '\b') {
        if (length == 0) {
            ui_pop_page();
            return true;
        }
        s_pin.text[length - 1] = '\0';
        show_pin("");
    } else if (character >= '0' && character <= '9' && length + 1 < sizeof(s_pin.text) &&
               !(s_pin.mode == PIN_ENTER && pin_wait())) {
        s_pin.text[length] = character;
        s_pin.text[length + 1] = '\0';
        show_pin("");
    }
    return true;
}

static void on_digit(lv_event_t *event)
{
    if (!ui_is_hold(event)) {
        ui_maintenance_character((char)(uintptr_t)lv_event_get_user_data(event));
    }
}

static void open_pin(pin_mode_t mode, void (*next)(void))
{
    lv_obj_t *page = ui_push_page(on_pin_closed);
    if (!page) {
        return;
    }
    s_pin.page = page;
    s_pin.mode = mode;
    s_pin.next = next;
    lv_obj_set_style_pad_row(page, 4, 0);
    s_pin.title = ui_add_text(page, "", COLOR_DIM);
    s_pin.dots = ui_label(page, &font_text_20, COLOR_TEXT);
    lv_obj_set_width(s_pin.dots, 130);
    s_pin.status = ui_label(page, &font_text_14, COLOR_ERROR);
    lv_obj_set_width(s_pin.status, FULL_WIDTH - 130 - GAP);
    static const char keys[] = "123456789\b0\r";
    for (size_t i = 0; keys[i]; i++) {
        lv_obj_t *key = ui_target(page, (FULL_WIDTH - 2 * GAP) / 3, 34, on_digit,
                                  (void *)(uintptr_t)keys[i]);
        bool digit = keys[i] >= '0';
        lv_obj_t *label = ui_label(key, digit ? &font_text_20 : &font_icon_16, COLOR_TEXT);
        lv_label_set_text(label, digit               ? (char[]){keys[i], '\0'}
                                 : keys[i] == '\b' ? ui_icon("arrow-left")
                                                   : ui_icon("check"));
        lv_obj_center(label);
        if (keys[i] == '5') {
            ui_set_focus(key);
        }
    }
    show_pin("");
    if (mode == PIN_ENTER) {
        show_pin_wait();
    }
}

void ui_maintenance_new_pin(void (*next)(void))
{
    open_pin(PIN_NEW, next);
}

/* --- Progress --- */

static const char *job_title(ha_job_t job)
{
    static const char *const titles[HA_JOB_COUNT] = {
        [HA_JOB_CHECK] = N_("Check the configuration"),
        [HA_JOB_RELOAD] = N_("Reload YAML"),
        [HA_JOB_RESTART] = N_("Restart Home Assistant"),
        [HA_JOB_BACKUP] = N_("Create a backup"),
        [HA_JOB_UPDATE] = N_("Install an update"),
        [HA_JOB_APP_RESTART] = N_("Restart an app"),
        [HA_JOB_REBOOT] = N_("Restart the host"),
        [HA_JOB_SHUTDOWN] = N_("Shut down the host"),
    };
    return tr(titles[job]);
}

static const char *done_text(const ha_maintenance_t *m)
{
    if (m->returned) {
        return tr("Home Assistant is running again");
    }
    switch (m->job) {
    case HA_JOB_CHECK:
        return tr("The configuration is valid");
    case HA_JOB_BACKUP:
        return tr("The backup was created");
    case HA_JOB_SHUTDOWN:
        return tr("Home Assistant is off. Turn it on again at the host.");
    default:
        return tr("Done");
    }
}

static void update_progress(void)
{
    const ha_maintenance_t *m = s_client->maintenance;
    if (!s_progress.page) {
        return;
    }
    const char *text = "";
    char buffer[128];
    lv_color_t color = COLOR_TEXT;
    switch (m->phase) {
    case HA_PHASE_NONE:
        break;
    case HA_PHASE_CHECKING:
        text = tr("Checking the configuration...");
        break;
    case HA_PHASE_RUNNING: {
        const ha_entity_t *update = ha_entities_find(&m->updates, m->argument);
        int percent = m->job == HA_JOB_UPDATE
                          ? (int)ha_entity_number(update, "update_percentage", -1)
                          : -1;
        text = tr("Running...");
        if (percent >= 0) {
            snprintf(buffer, sizeof(buffer), tr("Running... %d %%"), percent);
            text = buffer;
        }
        break;
    }
    case HA_PHASE_STOPPING:
        text = tr("Home Assistant is stopping...");
        break;
    case HA_PHASE_OFFLINE:
        text = tr("Waiting until Home Assistant is back...");
        break;
    case HA_PHASE_STARTING:
        text = tr("Connected, Home Assistant is starting...");
        break;
    case HA_PHASE_DONE:
        text = done_text(m);
        color = COLOR_GOOD;
        break;
    case HA_PHASE_FAILED:
        text = tr(m->problem);
        color = COLOR_ERROR;
        break;
    }
    bool busy = ha_maintenance_is_busy(s_client);
    if (strcmp(lv_label_get_text(s_progress.status), text) != 0) {
        lv_label_set_text(s_progress.status, text);
        lv_obj_set_style_text_color(s_progress.status, color, 0);
    }
    uint32_t seconds = ((busy ? s_client->now_ms : m->finished_ms) - m->started_ms) / 1000;
    snprintf(buffer, sizeof(buffer), "%u:%02u", (unsigned)(seconds / 60),
             (unsigned)(seconds % 60));
    if (strcmp(lv_label_get_text(s_progress.time), buffer) != 0) {
        lv_label_set_text(s_progress.time, buffer);
    }
    lv_label_set_text(lv_obj_get_child(s_progress.close, 1),
                      busy ? tr("Continue in the background") : tr("Close"));
}

static void on_progress_closed(void)
{
    s_progress.page = NULL;
    s_pages[PAGE_MAIN].outdated = true;
}

static void on_close(lv_event_t *event)
{
    if (!ui_is_hold(event)) {
        ui_pop_page();
    }
}

static void open_progress(void)
{
    lv_obj_t *page = ui_push_page(on_progress_closed);
    if (!page) {
        return;
    }
    const ha_maintenance_t *m = s_client->maintenance;
    s_progress.page = page;
    ui_add_heading(page, job_title(m->job));
    if (m->job == HA_JOB_UPDATE) {
        const ha_entity_t *update = ha_entities_find(&m->updates, m->argument);
        ui_add_text(page, ui_entity_name(update, m->argument), COLOR_TEXT);
    }
    for (size_t i = 0; m->job == HA_JOB_APP_RESTART && i < m->app_count; i++) {
        if (strcmp(m->apps[i].slug, m->argument) == 0) {
            ui_add_text(page, m->apps[i].name, COLOR_TEXT);
        }
    }
    s_progress.status = ui_add_text(page, "", COLOR_TEXT);
    s_progress.time = ui_add_text(page, "", COLOR_DIM);
    s_progress.close = ui_add_row(page, "close", "", on_close, NULL);
    ui_set_focus(s_progress.close);
    update_progress();
}

/* --- Starting a job --- */

static void run_job(void)
{
    if (ha_maintenance_run(s_client, s_wanted.job, s_wanted.argument)) {
        open_progress();
    } else {
        ui_show_message(tr("This action is not possible now"));
    }
}

static void ask(ha_job_t job, const char *argument, const char *question)
{
    if (ha_maintenance_is_busy(s_client)) {
        ui_show_message(tr("Another action is still running"));
        return;
    }
    s_wanted.job = job;
    snprintf(s_wanted.argument, sizeof(s_wanted.argument), "%s", argument);
    if (question) {
        ui_ask(question, run_job);
    } else {
        run_job();
    }
}

static const char *question(ha_job_t job)
{
    switch (job) {
    case HA_JOB_RELOAD:
        return tr("Reload the YAML configuration?\n\nRunning automations and scripts are "
                  "stopped.");
    case HA_JOB_RESTART:
        return tr("Restart Home Assistant?\n\nThe configuration is checked first. Then "
                  "dashboards and automations do not work for a few minutes.");
    case HA_JOB_BACKUP:
        return tr("Create a backup now?\n\nIt uses the settings of the automatic backups "
                  "and can take several minutes.");
    case HA_JOB_REBOOT:
        return tr("Restart the host?\n\nThe configuration is checked first. Then Home "
                  "Assistant and all apps are off for several minutes.");
    case HA_JOB_SHUTDOWN:
        return tr("Shut down the host?\n\nHome Assistant and all apps stop. The T-Deck "
                  "CANNOT turn the virtual machine or the computer on again, you have to "
                  "do that at the host.");
    default:
        return NULL; /* Changes nothing. */
    }
}

static void on_job(lv_event_t *event)
{
    if (!ui_is_hold(event)) {
        ha_job_t job = (ha_job_t)(uintptr_t)lv_event_get_user_data(event);
        ask(job, "", question(job));
    }
}

static void on_update(lv_event_t *event)
{
    const ha_entities_t *updates = &s_client->maintenance->updates;
    size_t index = (size_t)(uintptr_t)lv_event_get_user_data(event);
    /* The list may have changed since the page was built. */
    if (ui_is_hold(event) || s_pages[PAGE_UPDATES].outdated || index >= updates->count) {
        return;
    }
    const ha_entity_t *update = &updates->items[index];
    if (!s_client->maintenance->available[HA_JOB_UPDATE]) {
        ui_show_message(tr("Not allowed for this Home Assistant user"));
        return;
    }
    const char *version = ha_entity_text(update, "latest_version");
    char text[400];
    snprintf(text, sizeof(text), tr("Install %s %s?"), ui_entity_name(update, update->id),
             version ? version : "");
    strncat(text, "\n\n", sizeof(text) - strlen(text) - 1);
    strncat(text,
            ha_update_has_backup(update) ? tr("A backup is made first.")
                                         : tr("No backup is made."),
            sizeof(text) - strlen(text) - 1);
    strncat(text, " ", sizeof(text) - strlen(text) - 1);
    strncat(text, tr("Home Assistant or the device may restart afterwards."),
            sizeof(text) - strlen(text) - 1);
    ask(HA_JOB_UPDATE, update->id, text);
}

static void on_app(lv_event_t *event)
{
    size_t index = (size_t)(uintptr_t)lv_event_get_user_data(event);
    if (ui_is_hold(event) || s_pages[PAGE_APPS].outdated ||
        index >= s_client->maintenance->app_count) {
        return;
    }
    const ha_app_t *app = &s_client->maintenance->apps[index];
    char text[200];
    snprintf(text, sizeof(text),
             tr("Restart the app %s?\n\nIt does not work for a short time."), app->name);
    ask(HA_JOB_APP_RESTART, app->slug, text);
}

/* --- Pages --- */

static void build_notes(lv_obj_t *page, const ha_note_t *notes, size_t count,
                        const char *none)
{
    if (count == 0) {
        ui_add_text(page, none, COLOR_GOOD);
    }
    for (size_t i = 0; i < count && i < HA_MAX_NOTES; i++) {
        char text[sizeof(notes[i].text)];
        snprintf(text, sizeof(text), "%s", notes[i].text);
        if (!strchr(text, ' ')) {
            ui_make_readable(text); /* An identifier. */
        }
        ui_add_heading(page, notes[i].source);
        ui_add_text(page, text, COLOR_TEXT);
    }
    if (count > HA_MAX_NOTES) {
        char text[48];
        snprintf(text, sizeof(text), tr("%d more in Home Assistant"),
                 (int)(count - HA_MAX_NOTES));
        ui_add_text(page, text, COLOR_DIM);
    }
}

static void build_updates(lv_obj_t *page)
{
    const ha_entities_t *updates = &s_client->maintenance->updates;
    ui_add_heading(page, tr("Updates"));
    bool any = false;
    for (size_t i = 0; i < updates->count; i++) {
        const ha_entity_t *update = &updates->items[i];
        if (ha_update_is_available(update)) {
            const char *version = ha_entity_text(update, "latest_version");
            char text[160];
            snprintf(text, sizeof(text), "%s  %s", ui_entity_name(update, update->id),
                     version ? version : "");
            ui_add_row(page, "download", text, on_update, (void *)(uintptr_t)i);
            any = true;
        }
    }
    if (!any) {
        ui_add_text(page, tr("Everything is up to date"), COLOR_GOOD);
    }
}

static void build_apps(lv_obj_t *page)
{
    const ha_maintenance_t *m = s_client->maintenance;
    ui_add_heading(page, tr("Restart an app"));
    for (size_t i = 0; i < m->app_count; i++) {
        ui_add_row(page, m->apps[i].running ? "play" : "stop", m->apps[i].name, on_app,
                   (void *)(uintptr_t)i);
    }
    if (m->app_count == 0) {
        ui_add_text(page, tr("No apps found"), COLOR_DIM);
    }
}

static void open_page(page_t which);

static void on_page(lv_event_t *event)
{
    if (!ui_is_hold(event)) {
        open_page((page_t)(uintptr_t)lv_event_get_user_data(event));
    }
}

static void on_running(lv_event_t *event)
{
    if (!ui_is_hold(event)) {
        open_progress();
    }
}

static void pin_changed(void)
{
    ui_show_message(tr("The PIN was changed"));
}

static void on_change_pin(lv_event_t *event)
{
    if (!ui_is_hold(event)) {
        ui_maintenance_new_pin(pin_changed);
    }
}

static void add_count(lv_obj_t *page, const char *icon, const char *format, size_t count,
                      page_t target)
{
    char text[64];
    snprintf(text, sizeof(text), format, (int)count);
    lv_obj_t *row = ui_add_row(page, icon, text, on_page, (void *)(uintptr_t)target);
    if (count) {
        lv_obj_set_style_text_color(lv_obj_get_child(row, 0), COLOR_WARNING, 0);
    }
}

static void build_main(lv_obj_t *page)
{
    static const struct {
        ha_job_t job;
        const char *icon;
    } rows[] = {
        {HA_JOB_CHECK, "check-circle"}, {HA_JOB_RELOAD, "refresh"},
        {HA_JOB_BACKUP, "harddisk"},    {HA_JOB_APP_RESTART, "wrench"},
        {HA_JOB_RESTART, "refresh"},    {HA_JOB_REBOOT, "server"},
        {HA_JOB_SHUTDOWN, "power"},
    };
    const ha_maintenance_t *m = s_client->maintenance;
    bool online = s_client->state == HA_ONLINE;
    char text[80];
    snprintf(text, sizeof(text), "Home Assistant %s, %s", s_client->version,
             online ? tr("connected") : tr("not connected"));
    ui_add_text(page, text, online ? COLOR_GOOD : COLOR_ERROR);
    if (ha_maintenance_is_busy(s_client)) {
        ui_add_row(page, "timer-outline", job_title(m->job), on_running, NULL);
    }
    if (m->step != HA_LOAD_DONE) {
        ui_add_text(page, tr("Loading..."), COLOR_DIM);
    }
    if (m->step > HA_LOAD_REPAIRS) {
        add_count(page, "download", tr("Updates: %d"), ha_maintenance_update_count(s_client),
                  PAGE_UPDATES);
        add_count(page, "alert", tr("Repairs: %d"), m->repair_count, PAGE_REPAIRS);
    }
    if (m->step == HA_LOAD_DONE && m->admin) {
        add_count(page, "alert-circle", tr("Last errors: %d"), m->error_count, PAGE_ERRORS);
    }
    if (m->step == HA_LOAD_DONE) {
        ui_add_heading(page, tr("Actions"));
        if (!m->admin) {
            ui_add_text(page, tr("Only for administrators of Home Assistant. The access "
                                 "token belongs to a normal user."),
                        COLOR_DIM);
        } else if (!m->services_known) {
            ui_add_text(page, tr("The actions could not be loaded"), COLOR_ERROR);
        }
        for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
            ha_job_t job = rows[i].job;
            if (m->available[job]) {
                bool apps = job == HA_JOB_APP_RESTART;
                ui_add_row(page, rows[i].icon, job_title(job), apps ? on_page : on_job,
                           (void *)(uintptr_t)(apps ? (int)PAGE_APPS : (int)job));
            }
        }
    }
    ui_add_row(page, "key", tr("Change the PIN"), on_change_pin, NULL);
}

static void build(page_t which)
{
    const ha_maintenance_t *m = s_client->maintenance;
    lv_obj_t *page = s_pages[which].root;
    s_pages[which].outdated = false;
    switch (which) {
    case PAGE_MAIN:
        build_main(page);
        break;
    case PAGE_UPDATES:
        build_updates(page);
        break;
    case PAGE_REPAIRS:
        ui_add_heading(page, tr("Repairs"));
        build_notes(page, m->repairs, m->repair_count, tr("No open repairs"));
        break;
    case PAGE_ERRORS:
        ui_add_heading(page, tr("Last errors"));
        build_notes(page, m->errors, m->error_count, tr("No errors"));
        break;
    case PAGE_APPS:
        build_apps(page);
        break;
    case PAGE_COUNT:
        break;
    }
}

/* Builds a page again and keeps focus and position. */
static void rebuild(page_t which)
{
    lv_obj_t *page = s_pages[which].root;
    lv_obj_t *focus = ui_focus();
    int32_t y = lv_obj_get_scroll_y(page);
    const char *old = focus ? lv_label_get_text(lv_obj_get_child(focus, 1)) : "";
    char text[160];
    snprintf(text, sizeof(text), "%s", old);
    lv_obj_clean(page);
    build(which);
    lv_obj_update_layout(page);
    for (uint32_t i = 0; focus && i < lv_obj_get_child_count(page); i++) {
        /* Rows are the only children with an icon and a label. */
        lv_obj_t *row = lv_obj_get_child(page, (int32_t)i);
        if (lv_obj_get_child_count(row) == 2 &&
            strcmp(lv_label_get_text(lv_obj_get_child(row, 1)), text) == 0) {
            ui_set_focus(row);
            break;
        }
    }
    lv_obj_scroll_to_y(page, y, LV_ANIM_OFF);
}

static void on_page_closed(void)
{
    /* Pages are closed from the top, so this is the last one that is open. */
    for (int i = PAGE_COUNT - 1; i > PAGE_MAIN; i--) {
        if (s_pages[i].root) {
            s_pages[i].root = NULL;
            return;
        }
    }
    s_pages[PAGE_MAIN].root = NULL;
    ha_maintenance_close(s_client);
}

static void open_page(page_t which)
{
    lv_obj_t *page = ui_push_page(on_page_closed);
    if (page) {
        s_pages[which].root = page;
        build(which);
    }
}

static void open_area(void)
{
    ha_maintenance_open(s_client);
    open_page(PAGE_MAIN);
}

void ui_maintenance_open(void)
{
    /* Without a PIN nobody could be kept out, so choose one first. */
    open_pin(ui_setup_config()->pin[0] ? PIN_ENTER : PIN_NEW, open_area);
}

void ui_maintenance_update(void)
{
    for (int i = 0; i < PAGE_COUNT; i++) {
        s_pages[i].outdated = true;
    }
    update_progress();
}

static bool is_touched(void)
{
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i)) {
        if (lv_indev_get_state(i) == LV_INDEV_STATE_PRESSED) {
            return true;
        }
    }
    return false;
}

static void on_timer(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    if (s_pin.page && s_pin.mode == PIN_ENTER) {
        show_pin_wait();
    }
    if (!s_pages[PAGE_MAIN].root) {
        return;
    }
    update_progress();
    /* Nobody who finds the device should find this area open. */
    if (!ha_maintenance_is_busy(s_client) &&
        lv_display_get_inactive_time(NULL) > UI_LOCK_AFTER_MS) {
        ui_pop_all_pages();
        return;
    }
    for (int i = 0; i < PAGE_COUNT; i++) {
        if (s_pages[i].root && s_pages[i].outdated && ui_top_page() == s_pages[i].root &&
            !is_touched()) {
            rebuild((page_t)i);
        }
    }
}

void ui_maintenance_create(ha_client_t *client, const ui_platform_t *platform)
{
    s_client = client;
    s_platform = platform;
    lv_timer_create(on_timer, TIMER_MS, NULL);
}
