/* Touch, keyboard, trackball and display timeout. */
#pragma once

/* Call with the UI lock held, after ui_create(). */
void input_init(void);
/* brightness: 1 to 16. timeout_s: 0 means never off. Call with the UI lock held. */
void input_set_display(int brightness, int timeout_s);
