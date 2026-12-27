#ifndef ZICON_NK_H
#define ZICON_NK_H

#include <string.h>
#include "nuklear.h"
#include "zicon.h"
#include "nk_tip.h"

#define ZICON_NK_SMALL 16
#define ZICON_NK_MEDIUM 24
#define ZICON_NK_LARGE 32
#define ZICON_NK_PAD 8.0f
#define ZICON_NK_GAP 7.0f

#ifdef ZUI_IMPL

struct nk_image zicon_nk_image_styled(const char *name, int size, zicon_style_t style)
{
    struct nk_image img;
    memset(&img, 0, sizeof(img));
    const zicon_t *ic = zicon_get(name, size, style);
    if (ic)
        img = nk_subimage_ptr((void *)ic, (nk_ushort)ic->w, (nk_ushort)ic->h,
                              nk_rect(0, 0, (float)ic->w, (float)ic->h));
    return img;
}

struct nk_image zicon_nk_image(const char *name, int size)
{
    return zicon_nk_image_styled(name, size, ZICON_DEFAULT);
}

void zicon_nk_icon(struct nk_context *ctx, const char *name, int size, struct nk_color tint)
{
    struct nk_rect b;
    if (!nk_widget(&b, ctx))
        return;
    struct nk_image img = zicon_nk_image(name, size);
    if (!img.handle.ptr)
        return;
    float s = (float)size;
    if (s > b.w)
        s = b.w;
    if (s > b.h)
        s = b.h;
    struct nk_rect r = nk_rect(b.x + (b.w - s) * 0.5f, b.y + (b.h - s) * 0.5f, s, s);
    nk_draw_image(nk_window_get_canvas(ctx), r, &img, tint);
}

struct nk_color zicon_nk_item_color(const struct nk_style_item *it)
{
    return it->type == NK_STYLE_ITEM_COLOR ? it->data.color : nk_rgba(0, 0, 0, 0);
}

float zicon_nk_text_w(const struct nk_user_font *f, const char *s, int len)
{
    return f->width(f->userdata, f->height, s, len);
}

int zicon_nk_fit_text(const struct nk_user_font *f, const char *s, float avail,
                                    char *out, int cap, float *w)
{
    int len = (int)strlen(s);
    if (len >= cap - 3)
        len = cap - 4;
    if (len <= 0 || avail <= 0.0f)
        return 0;
    float full = zicon_nk_text_w(f, s, len);
    if (full <= avail && (int)strlen(s) == len) {
        memcpy(out, s, (size_t)len);
        out[len] = 0;
        *w = full;
        return len;
    }
    float dots = zicon_nk_text_w(f, "..", 2);
    while (len > 0 && zicon_nk_text_w(f, s, len) + dots > avail)
        len--;
    if (len <= 0)
        return 0;
    memcpy(out, s, (size_t)len);
    out[len] = '.';
    out[len + 1] = '.';
    out[len + 2] = 0;
    *w = zicon_nk_text_w(f, out, len + 2);
    return len + 2;
}

int zicon_nk_paint(struct nk_context *ctx, struct nk_rect b, struct nk_color fg,
                                 const char *name, int size, const char *label, nk_flags align)
{
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *font = ctx->style.font;
    struct nk_image img = zicon_nk_image(name, size);

    float isz = (float)size;
    if (isz > b.h - 4.0f)
        isz = b.h - 4.0f;
    if (isz > b.w - 4.0f)
        isz = b.w - 4.0f;
    if (isz < 8.0f)
        isz = 8.0f;

    char buf[96];
    float tw = 0.0f;
    int tlen = 0;
    int whole = 1;
    if (label && label[0]) {
        float avail = b.w - 2.0f * ZICON_NK_PAD - isz - ZICON_NK_GAP;
        tlen = zicon_nk_fit_text(font, label, avail, buf, (int)sizeof(buf), &tw);
        whole = tlen > 0 && !strcmp(buf, label);
    }

    float content = isz + (tlen ? ZICON_NK_GAP + tw : 0.0f);
    float x = (tlen && (align & NK_TEXT_ALIGN_LEFT)) ? b.x + ZICON_NK_PAD : b.x + (b.w - content) * 0.5f;
    if (x < b.x + 2.0f)
        x = b.x + 2.0f;
    if (img.handle.ptr)
        nk_draw_image(cv, nk_rect(x, b.y + (b.h - isz) * 0.5f, isz, isz), &img, fg);
    if (tlen)
        nk_draw_text(cv, nk_rect(x + isz + ZICON_NK_GAP, b.y + (b.h - font->height) * 0.5f, tw + 2.0f, font->height),
                     buf, tlen, font, nk_rgba(0, 0, 0, 0), fg);
    return whole;
}

int zicon_nk_press(struct nk_context *ctx, struct nk_rect b, int live, int *hover, int *down)
{
    const struct nk_input *in = &ctx->input;
    int click_in = live && nk_input_has_mouse_click_in_rect(in, NK_BUTTON_LEFT, b);
    *hover = live && nk_input_is_mouse_hovering_rect(in, b);
    *down = *hover && click_in && nk_input_is_mouse_down(in, NK_BUTTON_LEFT);
    return *hover && click_in && nk_input_is_mouse_pressed(in, NK_BUTTON_LEFT);
}

int zicon_nk_button_in(struct nk_context *ctx, const struct nk_style_button *st,
                                     const char *name, int size, const char *label,
                                     nk_flags align, const char *tip)
{
    struct nk_rect b;
    enum nk_widget_layout_states ws = nk_widget(&b, ctx);
    if (!ws)
        return 0;
    int hover, down;
    int clicked = zicon_nk_press(ctx, b, ws != NK_WIDGET_ROM, &hover, &down);

    const struct nk_style_item *bg = down ? &st->active : (hover ? &st->hover : &st->normal);
    struct nk_color fg = down ? st->text_active : (hover ? st->text_hover : st->text_normal);
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    struct nk_color bgc = zicon_nk_item_color(bg);
    if (bgc.a)
        nk_fill_rect(cv, b, st->rounding, bgc);
    if (st->border > 0.0f)
        nk_stroke_rect(cv, b, st->rounding, st->border, st->border_color);

    int whole = zicon_nk_paint(ctx, b, fg, name, size, label, align);
    if (hover) {
        if (tip && tip[0])
            nk_tip_set(tip);
        else if (!whole && label)
            nk_tip_set(label);
    }
    return clicked;
}

int zicon_nk_button(struct nk_context *ctx, const char *name, int size)
{
    return zicon_nk_button_in(ctx, &ctx->style.button, name, size, NULL, NK_TEXT_CENTERED, NULL);
}

int zicon_nk_button_tip(struct nk_context *ctx, const char *name, int size, const char *tip)
{
    return zicon_nk_button_in(ctx, &ctx->style.button, name, size, NULL, NK_TEXT_CENTERED, tip);
}

int zicon_nk_button_label(struct nk_context *ctx, const char *name, int size,
                                        const char *label, nk_flags align)
{
    return zicon_nk_button_in(ctx, &ctx->style.button, name, size, label, align, NULL);
}

int zicon_nk_selectable_in(struct nk_context *ctx, const char *name, int size,
                                         const char *label, nk_flags align, nk_bool *value,
                                         const char *tip)
{
    struct nk_rect b;
    enum nk_widget_layout_states ws = nk_widget(&b, ctx);
    if (!ws)
        return 0;
    const struct nk_style_selectable *ss = &ctx->style.selectable;
    int hover, down;
    int clicked = zicon_nk_press(ctx, b, ws != NK_WIDGET_ROM, &hover, &down);
    int on = value && *value;

    const struct nk_style_item *bg;
    struct nk_color fg;
    if (on) {
        bg = down ? &ss->pressed_active : (hover ? &ss->hover_active : &ss->normal_active);
        fg = down ? ss->text_pressed_active : (hover ? ss->text_hover_active : ss->text_normal_active);
    } else {
        bg = down ? &ss->pressed : (hover ? &ss->hover : &ss->normal);
        fg = down ? ss->text_pressed : (hover ? ss->text_hover : ss->text_normal);
    }
    struct nk_color bgc = zicon_nk_item_color(bg);
    if (bgc.a)
        nk_fill_rect(nk_window_get_canvas(ctx), b, ss->rounding, bgc);

    int whole = zicon_nk_paint(ctx, b, fg, name, size, label, align);
    if (hover) {
        if (tip && tip[0])
            nk_tip_set(tip);
        else if (!whole && label)
            nk_tip_set(label);
    }
    if (clicked && value)
        *value = !*value;
    return clicked;
}

int zicon_nk_selectable(struct nk_context *ctx, const char *name, int size,
                                      const char *label, nk_flags align, nk_bool *value)
{
    return zicon_nk_selectable_in(ctx, name, size, label, align, value, NULL);
}

int zicon_nk_selectable_tip(struct nk_context *ctx, const char *name, int size,
                                          const char *tip, nk_bool *value)
{
    return zicon_nk_selectable_in(ctx, name, size, NULL, NK_TEXT_CENTERED, value, tip);
}

int zicon_nk_contextual_item(struct nk_context *ctx, const char *name, int size,
                                           const char *label, nk_flags align)
{
    int clicked = zicon_nk_button_in(ctx, &ctx->style.contextual_button, name, size, label, align, NULL);
    if (clicked)
        nk_contextual_close(ctx);
    return clicked;
}

void zicon_nk_label(struct nk_context *ctx, const char *name, int size,
                                  const char *text, nk_flags align, struct nk_color tint)
{
    nk_layout_row_template_begin(ctx, (float)size + 8.0f);
    nk_layout_row_template_push_static(ctx, (float)size + 12.0f);
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_end(ctx);
    zicon_nk_icon(ctx, name, size, tint);
    nk_label(ctx, text, align);
}

#else

struct nk_image zicon_nk_image_styled(const char *name, int size, zicon_style_t style);
struct nk_image zicon_nk_image(const char *name, int size);
void zicon_nk_icon(struct nk_context *ctx, const char *name, int size, struct nk_color tint);
struct nk_color zicon_nk_item_color(const struct nk_style_item *it);
float zicon_nk_text_w(const struct nk_user_font *f, const char *s, int len);
int zicon_nk_fit_text(const struct nk_user_font *f, const char *s, float avail,
                                    char *out, int cap, float *w);
int zicon_nk_paint(struct nk_context *ctx, struct nk_rect b, struct nk_color fg,
                                 const char *name, int size, const char *label, nk_flags align);
int zicon_nk_press(struct nk_context *ctx, struct nk_rect b, int live, int *hover, int *down);
int zicon_nk_button_in(struct nk_context *ctx, const struct nk_style_button *st,
                                     const char *name, int size, const char *label,
                                     nk_flags align, const char *tip);
int zicon_nk_button(struct nk_context *ctx, const char *name, int size);
int zicon_nk_button_tip(struct nk_context *ctx, const char *name, int size, const char *tip);
int zicon_nk_button_label(struct nk_context *ctx, const char *name, int size,
                                        const char *label, nk_flags align);
int zicon_nk_selectable_in(struct nk_context *ctx, const char *name, int size,
                                         const char *label, nk_flags align, nk_bool *value,
                                         const char *tip);
int zicon_nk_selectable(struct nk_context *ctx, const char *name, int size,
                                      const char *label, nk_flags align, nk_bool *value);
int zicon_nk_selectable_tip(struct nk_context *ctx, const char *name, int size,
                                          const char *tip, nk_bool *value);
int zicon_nk_contextual_item(struct nk_context *ctx, const char *name, int size,
                                           const char *label, nk_flags align);
void zicon_nk_label(struct nk_context *ctx, const char *name, int size,
                                  const char *text, nk_flags align, struct nk_color tint);

#endif
#endif
