/* Nightly capture upload (T-6396); implementation in muse_upload.c. */
#pragma once

void muse_upload_start(void);
void muse_upload_console(const char *line);
bool muse_upload_wants_wifi(void);   /* Link's keeper holds the station up */
bool muse_upload_holds_wifi(void);   /* ...and only because of the upload */
