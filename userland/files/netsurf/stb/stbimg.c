#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "netsurf/inttypes.h"
#include "utils/utils.h"
#include "utils/log.h"
#include "utils/messages.h"
#include "netsurf/bitmap.h"
#include "content/llcache.h"
#include "content/content.h"
#include "content/content_protected.h"
#include "content/content_factory.h"
#include "desktop/gui_internal.h"
#include "desktop/bitmap.h"

#include "image/image_cache.h"
#include "image/stbimg.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#include "stb_image.h"

static nserror nsstb_create(const content_handler *handler,
		lwc_string *imime_type, const struct http_parameter *params,
		llcache_handle *llcache, const char *fallback_charset,
		bool quirks, struct content **c)
{
	struct content *stb;
	nserror error;

	stb = calloc(1, sizeof(struct content));
	if (stb == NULL)
		return NSERROR_NOMEM;

	error = content__init(stb, handler, imime_type, params,
			      llcache, fallback_charset, quirks);
	if (error != NSERROR_OK) {
		free(stb);
		return error;
	}

	*c = stb;
	return NSERROR_OK;
}

static struct bitmap *nsstb_cache_convert(struct content *c)
{
	const uint8_t *data;
	size_t size;
	int w, h, comp;
	unsigned char *rgba;
	struct bitmap *bitmap;
	uint8_t *pixels;
	size_t rowstride;
	int x, y;

	data = content__get_source_data(c, &size);
	if (data == NULL || size == 0)
		return NULL;

	rgba = stbi_load_from_memory(data, (int)size, &w, &h, &comp, 4);
	if (rgba == NULL)
		return NULL;

	bitmap = guit->bitmap->create(w, h, BITMAP_NONE);
	if (bitmap == NULL) {
		stbi_image_free(rgba);
		return NULL;
	}

	pixels = guit->bitmap->get_buffer(bitmap);
	if (pixels == NULL) {
		guit->bitmap->destroy(bitmap);
		stbi_image_free(rgba);
		return NULL;
	}
	rowstride = guit->bitmap->get_rowstride(bitmap);

	for (y = 0; y < h; y++) {
		const unsigned char *src = rgba + (size_t)y * w * 4;
		uint8_t *dst = pixels + y * rowstride;
		for (x = 0; x < w; x++) {
			dst[x * 4 + bitmap_layout.r] = src[x * 4];
			dst[x * 4 + bitmap_layout.g] = src[x * 4 + 1];
			dst[x * 4 + bitmap_layout.b] = src[x * 4 + 2];
			dst[x * 4 + bitmap_layout.a] = src[x * 4 + 3];
		}
	}
	stbi_image_free(rgba);

	{
		bool opaque = bitmap_test_opaque((void *)bitmap);
		guit->bitmap->set_opaque((void *)bitmap, opaque);
		bitmap_format_to_client((void *)bitmap, &(bitmap_fmt_t) {
			.layout = bitmap_fmt.layout,
			.pma = opaque ? bitmap_fmt.pma : false,
		});
		guit->bitmap->modified((void *)bitmap);
	}

	return bitmap;
}

static bool nsstb_convert(struct content *c)
{
	const uint8_t *data;
	size_t size;
	int w, h, comp;
	char *title;
	union content_msg_data msg_data;

	data = content__get_source_data(c, &size);
	if (data == NULL || !stbi_info_from_memory(data, (int)size, &w, &h, &comp)) {
		msg_data.errordata.errorcode = NSERROR_UNKNOWN;
		msg_data.errordata.errormsg = "Unsupported or corrupt image";
		content_broadcast(c, CONTENT_MSG_ERROR, &msg_data);
		return false;
	}

	c->width = w;
	c->height = h;
	c->size = (size_t)w * h * 4;

	image_cache_add(c, NULL, nsstb_cache_convert);

	title = messages_get_buff("PNGTitle",
			nsurl_access_leaf(llcache_handle_get_url(c->llcache)),
			c->width, c->height);
	if (title != NULL) {
		content__set_title(c, title);
		free(title);
	}

	content_set_ready(c);
	content_set_done(c);
	content_set_status(c, "");

	return true;
}

static nserror nsstb_clone(const struct content *old, struct content **newc)
{
	struct content *stb_c;
	nserror error;

	stb_c = calloc(1, sizeof(struct content));
	if (stb_c == NULL)
		return NSERROR_NOMEM;

	error = content__clone(old, stb_c);
	if (error != NSERROR_OK) {
		content_destroy(stb_c);
		return error;
	}

	if ((old->status == CONTENT_STATUS_READY) ||
	    (old->status == CONTENT_STATUS_DONE)) {
		if (nsstb_convert(stb_c) == false) {
			content_destroy(stb_c);
			return NSERROR_CLONE_FAILED;
		}
	}

	*newc = stb_c;
	return NSERROR_OK;
}

static const content_handler nsstb_content_handler = {
	.create = nsstb_create,
	.data_complete = nsstb_convert,
	.destroy = image_cache_destroy,
	.redraw = image_cache_redraw,
	.clone = nsstb_clone,
	.get_internal = image_cache_get_internal,
	.type = image_cache_content_type,
	.is_opaque = image_cache_is_opaque,
	.no_share = false,
};

static const char *nsstb_types[] = {
	"image/png",
	"image/x-png",
	"image/jpeg",
	"image/jpg",
	"image/pjpeg"
};

CONTENT_FACTORY_REGISTER_TYPES(nsstb, nsstb_types, nsstb_content_handler);
