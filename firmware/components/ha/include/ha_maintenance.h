/* Maintenance of Home Assistant: overview and actions for administrators. Portable. Call
 * everything with the lock of the client. client->maintenance is NULL before the first
 * ha_maintenance_open(); every change is reported with HA_CHANGED_MAINTENANCE. */
#pragma once

#include <stdint.h>

#include "ha_entities.h"

#define HA_MAX_APPS 40
#define HA_MAX_NOTES 10

typedef struct ha_client ha_client_t;

typedef enum {
    HA_JOB_CHECK,
    HA_JOB_RELOAD,
    HA_JOB_RESTART,
    HA_JOB_BACKUP,
    HA_JOB_UPDATE,      /* Argument: entity ID. */
    HA_JOB_APP_RESTART, /* Argument: slug. */
    HA_JOB_REBOOT,
    HA_JOB_SHUTDOWN,
    HA_JOB_COUNT,
} ha_job_t;

typedef enum {
    HA_PHASE_NONE, /* No job yet. */
    HA_PHASE_CHECKING, /* The configuration, before a restart. */
    HA_PHASE_RUNNING,
    HA_PHASE_STOPPING, /* Accepted, the connection will end. */
    HA_PHASE_OFFLINE,
    HA_PHASE_STARTING, /* Connected again, but not everything is loaded. */
    HA_PHASE_DONE,
    HA_PHASE_FAILED, /* See problem. */
} ha_phase_t;

typedef enum {
    HA_LOAD_USER,
    HA_LOAD_REGISTRY,
    HA_LOAD_SERVICES,
    HA_LOAD_REPAIRS,
    HA_LOAD_ERRORS,
    HA_LOAD_APPS,
    HA_LOAD_DONE,
} ha_load_step_t;

typedef struct {
    char slug[64];
    char name[48];
    bool running;
} ha_app_t;

typedef struct {
    char source[56];
    char text[200];
} ha_note_t;

typedef struct {
    ha_load_step_t step;
    bool admin;          /* Known after HA_LOAD_USER. */
    bool services_known; /* False if the list of actions could not be loaded. */
    bool available[HA_JOB_COUNT];
    ha_entities_t updates; /* All update entities, "on" means available. */
    size_t repair_count, error_count, app_count; /* May be larger than the lists. */
    ha_note_t repairs[HA_MAX_NOTES];
    ha_note_t errors[HA_MAX_NOTES]; /* Newest first. */
    ha_app_t apps[HA_MAX_APPS];

    ha_job_t job;
    ha_phase_t phase;
    char argument[96];
    char problem[200]; /* English, or a text of Home Assistant. */
    bool returned; /* The job ended because the connection came back. */
    uint32_t started_ms, finished_ms;

    /* Internal. */
    bool open;
    bool sent; /* The request of this step is on its way. */
    bool old_app_action;
    uint32_t subscription;
    uint32_t phase_ms, polled_ms;
} ha_maintenance_t;

/* Loads the overview and follows the updates until ha_maintenance_close(). */
void ha_maintenance_open(ha_client_t *client);
void ha_maintenance_close(ha_client_t *client);
/* Only one job at a time. Returns false if it was not started. argument may be NULL. The
 * job continues after ha_maintenance_close(). */
bool ha_maintenance_run(ha_client_t *client, ha_job_t job, const char *argument);
bool ha_maintenance_is_busy(const ha_client_t *client);
size_t ha_maintenance_update_count(const ha_client_t *client);
bool ha_update_is_available(const ha_entity_t *update);
/* Whether a backup can be made before the installation. */
bool ha_update_has_backup(const ha_entity_t *update);
