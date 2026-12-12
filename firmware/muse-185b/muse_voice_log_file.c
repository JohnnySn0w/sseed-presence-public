#define _POSIX_C_SOURCE 200809L

#include "muse_voice_log_file.h"

#include <stdio.h>
#include <unistd.h>

#include "muse_voice_log.h"

bool muse_voice_log_file_append(const char *active, const char *previous,
                                const void *batch, size_t len,
                                char *tail, size_t tail_cap, bool *rotated)
{
    if (rotated) *rotated = false;
    if (!active || !previous || !batch || !len || !tail || !tail_cap) return false;

    size_t current = 0;
    FILE *f = fopen(active, "r+b");
    if (f) {
        if (fseek(f, 0, SEEK_END) != 0) {
            fclose(f);
            return false;
        }
        long end = ftell(f);
        if (end < 0) {
            fclose(f);
            return false;
        }
        current = (size_t)end;
        if (current) {
            size_t tail_len = current < tail_cap ? current : tail_cap;
            size_t base = current - tail_len;
            if (fseek(f, (long)base, SEEK_SET) != 0 ||
                fread(tail, 1, tail_len, f) != tail_len) {
                fclose(f);
                return false;
            }
            size_t safe = muse_voice_log_recover_size(tail, tail_len, base);
            if (safe != current) {
                if (fflush(f) != 0 || ftruncate(fileno(f), (off_t)safe) != 0) {
                    fclose(f);
                    return false;
                }
                current = safe;
            }
        }
        if (fclose(f) != 0) return false;
    }

    if (muse_voice_log_should_rotate(current, len)) {
        (void)unlink(previous);
        if (current && rename(active, previous) != 0) return false;
        if (rotated) *rotated = true;
    }

    f = fopen(active, "ab");
    if (!f) return false;
    bool ok = fwrite(batch, 1, len, f) == len &&
              fflush(f) == 0 && fsync(fileno(f)) == 0;
    if (fclose(f) != 0) ok = false;
    return ok;
}
