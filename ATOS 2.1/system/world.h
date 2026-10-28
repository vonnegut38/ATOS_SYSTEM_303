/*
 * world.h - ATOS host side of the "TOS world" (EmuTOS with MACHINE_ATOS)
 */
#ifndef SYSTEM_WORLD_H
#define SYSTEM_WORLD_H

#include <stdint.h>

/* Load the world image and fill the host table at 0x03F00000.
   Returns 0 when the table is ready (the image copy may still be pending). */
int world_load(const char *name);
/* Hand the machine over to the loaded world (no return path yet). */
int world_enter(void);
/* Windowed world: make it runnable, then give it one slice per main-loop pass. */
int world_start(void);
void world_service(void);
/* Show the world's screen in an ATOS window (main loop, rate-limited). */
void world_present(void);
/* Input routing (kernel_exception.c): the TOS window's pseudo pid. */
int world_owns_pid(uint32_t pid);
/* Double-click on a TOS program: run it in the world (-1 = world not running). */
int32_t world_request_run(const char *atos_path);
void world_test_autorun(void);
int world_keyboard(void);
int world_mouse(uint32_t buttons, int32_t x, int32_t y);
/* 50 Hz tick forwarded from ATOS Timer C (interrupt context). */
void world_tick_isr(void);

extern volatile uint32_t g_world_load_stage;   /* 0 idle, 1 table, 2 image, 3 ready */
extern volatile uint32_t g_world_entry;
extern volatile uint32_t g_world_image_size;
extern volatile uint32_t g_world_ticks_in;
extern volatile uint32_t g_world_tt_bytes;
/* Why the last world_load() refused an image (0 = no refusal; 7 = no ST pool). */
extern volatile uint32_t g_world_load_reason;

#endif
