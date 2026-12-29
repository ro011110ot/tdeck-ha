/* Stored settings and the settings file on the SD card. Everything here blocks: call it
 * from the main task and without the UI lock. */
#pragma once

#include "config.h"

/* Returns false if the storage cannot be used. It is never erased, because other firmware
 * uses it as well. */
bool settings_init(void);
/* Returns false if nothing valid is stored. */
bool settings_load(config_t *config);
bool settings_save(const config_t *config);
/* Deletes only the settings of this firmware. */
void settings_reset(void);

/* Changes the fields that occur in the file. The card must be mounted. */
bool settings_import(config_t *config, char error[CONFIG_ERROR_SIZE]);
/* Whether there is a file that was not seen before. Marks it as seen. */
bool settings_file_is_new(void);
/* Removes password, token and PIN from the file. */
bool settings_clean_file(void);
