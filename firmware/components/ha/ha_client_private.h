/* Between ha_client.c and ha_maintenance.c. */
#pragma once

#include "ha_client.h"

enum {
    REQUEST_MAINTENANCE = 100, /* The current ha_load_step_t. */
    REQUEST_JOB,
    REQUEST_STARTED, /* Asks whether Home Assistant finished its start. */
    REQUEST_WATCH,   /* Subscription of the updates. */
};

/* Takes ownership of message, which may be NULL. Returns 0 if it was not sent. */
uint32_t ha_client_request(ha_client_t *client, int kind, const char *type,
                           cJSON *message);
void ha_client_cancel(ha_client_t *client, int kind);
bool ha_client_send_call(ha_client_t *client, int kind, const char *service,
                         const cJSON *data, const cJSON *target);
void ha_client_notify(ha_client_t *client, unsigned what);

/* result is NULL after an error, then problem says why. */
void ha_maintenance_answer(ha_client_t *client, int kind, const cJSON *result,
                           const char *problem);
/* Returns false if the event does not belong to the maintenance. */
bool ha_maintenance_event(ha_client_t *client, double id, const cJSON *event);
void ha_maintenance_connected(ha_client_t *client);
void ha_maintenance_disconnected(ha_client_t *client);
void ha_maintenance_rejected(ha_client_t *client);
/* A message was lost. Returns true if it was probably an answer for the maintenance. */
bool ha_maintenance_lost(ha_client_t *client);
void ha_maintenance_tick(ha_client_t *client);
/* Home Assistant will be back soon, so try more often. */
bool ha_maintenance_waits(const ha_client_t *client);
void ha_maintenance_free(ha_client_t *client);
