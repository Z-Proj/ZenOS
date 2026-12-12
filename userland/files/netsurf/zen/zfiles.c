#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "utils/errors.h"
#include "netsurf/browser_window.h"
#include "netsurf/download.h"
#include "desktop/download.h"
#include "framebuffer/schedule.h"
#include "framebuffer/zfiles.h"

#include "shelf_dialog.h"

#define ZF_POLL_MS 100
#define ZF_PATH_MAX 1024

static shelf_dialog_t up_dialog;
static struct browser_window *up_bw;
static struct form_control *up_gadget;

struct gui_download_window {
	struct download_context *ctx;
	shelf_dialog_t dialog;
	FILE *file;
	char temp[64];
	char target[ZF_PATH_MAX];
	bool chosen;
	bool complete;
	bool failed;
};

static void zf_upload_poll(void *p)
{
	char path[ZF_PATH_MAX];
	int r = shelf_dialog_poll(&up_dialog, path, sizeof(path));

	(void)p;
	if (r < 0) {
		framebuffer_schedule(ZF_POLL_MS, zf_upload_poll, NULL);
		return;
	}
	if (r > 0 && up_bw != NULL) {
		path[strcspn(path, "\r\n")] = '\0';
		if (path[0] != '\0')
			browser_window_set_gadget_filename(up_bw, up_gadget, path);
	}
	up_bw = NULL;
	up_gadget = NULL;
}

void zfiles_upload(struct browser_window *bw, struct form_control *gadget)
{
	if (up_dialog.pid)
		return;
	if (shelf_dialog_start(&up_dialog, "--open", "Upload file", "/", NULL, NULL, NULL) != 0)
		return;
	up_bw = bw;
	up_gadget = gadget;
	framebuffer_schedule(ZF_POLL_MS, zf_upload_poll, NULL);
}

void zfiles_cancel_upload(struct browser_window *bw)
{
	if (up_bw == bw) {
		up_bw = NULL;
		up_gadget = NULL;
	}
}

static int zf_move(const char *from, const char *to)
{
	char buf[4096];
	size_t n;
	int rc = 0;
	FILE *in, *out;

	if (rename(from, to) == 0)
		return 0;
	in = fopen(from, "rb");
	if (in == NULL)
		return -1;
	out = fopen(to, "wb");
	if (out == NULL) {
		fclose(in);
		return -1;
	}
	while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
		if (fwrite(buf, 1, n, out) != n) {
			rc = -1;
			break;
		}
	}
	if (ferror(in))
		rc = -1;
	fclose(in);
	if (fclose(out) != 0)
		rc = -1;
	if (rc == 0)
		unlink(from);
	else
		unlink(to);
	return rc;
}

static void zf_download_free(struct gui_download_window *dw)
{
	if (dw->file != NULL)
		fclose(dw->file);
	unlink(dw->temp);
	download_context_destroy(dw->ctx);
	free(dw);
}

static void zf_download_step(struct gui_download_window *dw)
{
	if (dw->dialog.pid)
		return;
	if (!dw->chosen || dw->failed) {
		if (!dw->complete)
			download_context_abort(dw->ctx);
		zf_download_free(dw);
		return;
	}
	if (!dw->complete)
		return;
	if (fclose(dw->file) == 0 && zf_move(dw->temp, dw->target) != 0)
		fprintf(stderr, "netsurf: could not save %s\n", dw->target);
	dw->file = NULL;
	zf_download_free(dw);
}

static void zf_download_poll(void *p)
{
	struct gui_download_window *dw = p;
	int r = shelf_dialog_poll(&dw->dialog, dw->target, sizeof(dw->target));

	if (r < 0) {
		framebuffer_schedule(ZF_POLL_MS, zf_download_poll, dw);
		return;
	}
	if (r > 0) {
		dw->target[strcspn(dw->target, "\r\n")] = '\0';
		dw->chosen = dw->target[0] != '\0';
	}
	zf_download_step(dw);
}

static struct gui_download_window *zf_download_create(struct download_context *ctx,
		struct gui_window *parent)
{
	static unsigned seq;
	struct gui_download_window *dw = calloc(1, sizeof(*dw));

	(void)parent;
	if (dw == NULL)
		return NULL;
	dw->ctx = ctx;
	snprintf(dw->temp, sizeof(dw->temp), "/.netsurf_dl_%d_%u", (int)getpid(), seq++);
	dw->file = fopen(dw->temp, "wb");
	if (dw->file == NULL ||
	    shelf_dialog_start(&dw->dialog, "--save", "Save download", "/", NULL,
			download_context_get_filename(ctx), NULL) != 0) {
		if (dw->file != NULL)
			fclose(dw->file);
		unlink(dw->temp);
		free(dw);
		return NULL;
	}
	framebuffer_schedule(ZF_POLL_MS, zf_download_poll, dw);
	return dw;
}

static nserror zf_download_data(struct gui_download_window *dw,
		const char *data, unsigned int size)
{
	if (!dw->failed && fwrite(data, 1, size, dw->file) != size)
		dw->failed = true;
	return NSERROR_OK;
}

static void zf_download_error(struct gui_download_window *dw, const char *error_msg)
{
	fprintf(stderr, "netsurf: download failed: %s\n", error_msg);
	dw->failed = true;
	dw->complete = true;
	zf_download_step(dw);
}

static void zf_download_done(struct gui_download_window *dw)
{
	dw->complete = true;
	zf_download_step(dw);
}

static struct gui_download_table download_table = {
	.create = zf_download_create,
	.data = zf_download_data,
	.error = zf_download_error,
	.done = zf_download_done,
};

struct gui_download_table *zfiles_download_table = &download_table;
