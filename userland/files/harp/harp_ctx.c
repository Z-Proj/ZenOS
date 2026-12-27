#include <stdint.h>

#include "harp_wm.h"
#include "harp_draw.h"
#include "harp_ctx.h"

#define CTX_W 216
#define ROW_H 26
#define SEP_H 9
#define PAD 6
#define RADIUS 10
#define FONT 13
#define MARGIN 40

typedef struct
{
    const char *label;
    int action;
} row_t;

static const row_t desk_rows[] = {
    {"New Folder", CTX_NEW_FOLDER}, {"New File", CTX_NEW_FILE}, {0, 0},
    {"Open Files", CTX_FILES}, {"Open Terminal", CTX_TERMINAL}, {0, 0},
    {"Take Screenshot", CTX_SCREENSHOT}, {"Refresh", CTX_REFRESH}, {0, 0},
    {"Desktop Settings...", CTX_SETTINGS}};

static const row_t item_rows[] = {
    {"Open", CTX_OPEN}, {"Show in Files", CTX_SHOW}, {0, 0},
    {"New Folder", CTX_NEW_FOLDER}, {"New File", CTX_NEW_FILE}, {0, 0},
    {"Delete", CTX_DELETE}};

static const row_t *rows;
static int row_count, open_flag, ox, oy, height, hover = -1, armed;

static void touch(void)
{
    damage_rect(ox - MARGIN, oy - MARGIN, CTX_W + MARGIN * 2, height + MARGIN * 2);
}

static int row_y(int index)
{
    int y = oy + PAD;
    for (int i = 0; i < index; i++)
        y += rows[i].label ? ROW_H : SEP_H;
    return y;
}

static int row_at(int x, int y)
{
    if (x < ox + PAD || x >= ox + CTX_W - PAD)
        return -1;
    for (int i = 0; i < row_count; i++)
        if (rows[i].label && y >= row_y(i) && y < row_y(i) + ROW_H)
            return i;
    return -1;
}

void ctx_close(void)
{
    if (!open_flag)
        return;
    touch();
    open_flag = 0;
}

void ctx_open(int x, int y, int on_item)
{
    ctx_close();
    rows = on_item ? item_rows : desk_rows;
    row_count = on_item ? (int)(sizeof(item_rows) / sizeof(item_rows[0]))
                        : (int)(sizeof(desk_rows) / sizeof(desk_rows[0]));
    oy = 0;
    height = row_y(row_count) + PAD;
    ox = x + CTX_W + 8 > (int)SCR_W ? x - CTX_W : x;
    oy = y + height + 8 > (int)SCR_H ? y - height : y;
    if (ox < 4)
        ox = 4;
    if (oy < 4)
        oy = 4;
    hover = -1;
    armed = 0;
    open_flag = 1;
    touch();
}

int ctx_is_open(void) { return open_flag; }

void ctx_hover(int x, int y)
{
    int hit = row_at(x, y);
    if (hit == hover)
        return;
    hover = hit;
    armed = 0;
    touch();
}

int ctx_click(int x, int y)
{
    int hit = row_at(x, y);
    if (hit < 0)
    {
        if (x < ox || x >= ox + CTX_W || y < oy || y >= oy + height)
            ctx_close();
        return CTX_NONE;
    }
    if (rows[hit].action == CTX_DELETE && !armed)
    {
        armed = 1;
        hover = hit;
        touch();
        return CTX_NONE;
    }
    ctx_close();
    return rows[hit].action;
}

void ctx_draw(void)
{
    if (!open_flag || !clip_hit(ox - MARGIN, oy - MARGIN, CTX_W + MARGIN * 2, height + MARGIN * 2))
        return;
    draw_set_alpha(255);
    bb_shadow(ox, oy, CTX_W, height, RADIUS, 22, 8, 130);
    bb_rrect_backdrop(ox, oy, CTX_W, height, RADIUS);
    bb_rrect_a(ox, oy, CTX_W, height, RADIUS, 0xC41C1E24u, ROUND_ALL);
    bb_rrect_ring(ox, oy, CTX_W, height, RADIUS, 0x2EFFFFFFu);
    for (int i = 0; i < row_count; i++)
    {
        int y = row_y(i);
        if (!rows[i].label)
        {
            bb_rect_a(ox + PAD + 8, y + SEP_H / 2, CTX_W - (PAD + 8) * 2, 1, 0x26FFFFFFu);
            continue;
        }
        int danger = rows[i].action == CTX_DELETE;
        if (i == hover)
            bb_rrect_a(ox + PAD, y, CTX_W - PAD * 2, ROW_H, 6, danger ? 0xFFE5484Du : 0xFF0A84FFu, ROUND_ALL);
        uint32_t color = i != hover && danger ? 0xFF6B70u : 0xF2F4F6u;
        bb_text_at(ox + PAD + 10, text_baseline(y, ROW_H, FONT), FONT, color,
                   danger && armed ? "Click Again to Delete" : rows[i].label);
    }
}
