#ifndef NETSURF_FB_ZFILES_H
#define NETSURF_FB_ZFILES_H

struct browser_window;
struct form_control;
struct gui_download_table;

void zfiles_upload(struct browser_window *bw, struct form_control *gadget);
void zfiles_cancel_upload(struct browser_window *bw);
extern struct gui_download_table *zfiles_download_table;

#endif
