/* Filesystem backend for the bounded Mote voice-state journal (T-7020). */
#pragma once

#include <stdbool.h>
#include <stddef.h>

/* Repair a partial tail, rotate active to previous when needed, then append
 * and sync one complete batch. `tail` is caller-owned scratch storage. */
bool muse_voice_log_file_append(const char *active, const char *previous,
                                const void *batch, size_t len,
                                char *tail, size_t tail_cap, bool *rotated);
