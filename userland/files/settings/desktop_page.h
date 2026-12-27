#pragma once

#include <dirent.h>
#include <sys/stat.h>

static const char *desk_dir(void)
{
    static char path[192];
    const char *home = getenv("HOME");
    snprintf(path, sizeof(path), "%s%s/Desktop", DRIVE_ROOT, home && home[0] == '/' && home[1] ? home : "/root");
    return path;
}

#define DESK_DIR desk_dir()
#define DESK_ICONS DRIVE_ROOT "/lib/harp/icons"
#define MAX_DESK 48
#define MAX_DESK_ICONS 64

typedef struct
{
    char name[48], exec[96], icon[48], file[64];
    int name_len, exec_len;
} desk_entry_t;

static desk_entry_t desk[MAX_DESK];
static char desk_icons[MAX_DESK_ICONS][48];
static const char *desk_icon_items[MAX_DESK_ICONS];
static char desk_gone[MAX_DESK][64];
static int desk_count, desk_icon_count, desk_gone_count;
static char desk_status[80];

static void load_desktop(void)
{
    struct dirent *de;
    desk_count = desk_gone_count = 0;
    snprintf(desk_icons[0], sizeof(desk_icons[0]), "Default");
    desk_icon_count = 1;

    DIR *d = opendir(DESK_ICONS);
    while (d && desk_icon_count < MAX_DESK_ICONS && (de = readdir(d)))
    {
        char *ext = strrchr(de->d_name, '.');
        if (!ext || strcmp(ext, ".png"))
            continue;
        snprintf(desk_icons[desk_icon_count++], sizeof(desk_icons[0]), "%.*s",
                 (int)(ext - de->d_name), de->d_name);
    }
    if (d)
        closedir(d);
    for (int i = 0; i < desk_icon_count; i++)
        desk_icon_items[i] = desk_icons[i];

    d = opendir(DESK_DIR);
    while (d && desk_count < MAX_DESK && (de = readdir(d)))
    {
        char *ext = strrchr(de->d_name, '.');
        if (de->d_name[0] == '.' || !ext || strcmp(ext, ".app"))
            continue;
        desk_entry_t *e = &desk[desk_count];
        memset(e, 0, sizeof(*e));
        snprintf(e->file, sizeof(e->file), "%s", de->d_name);
        snprintf(e->name, sizeof(e->name), "%.*s", (int)(ext - de->d_name), de->d_name);

        char path[192], line[128];
        snprintf(path, sizeof(path), "%s/%s", DESK_DIR, de->d_name);
        FILE *fp = fopen(path, "r");
        if (fp)
        {
            if (fgets(line, sizeof(line), fp))
                snprintf(e->exec, sizeof(e->exec), "%.*s", (int)strcspn(line, "\r\n"), line);
            if (fgets(line, sizeof(line), fp))
                snprintf(e->icon, sizeof(e->icon), "%.*s", (int)strcspn(line, "\r\n"), line);
            fclose(fp);
        }
        e->name_len = (int)strlen(e->name);
        e->exec_len = (int)strlen(e->exec);
        desk_count++;
    }
    if (d)
        closedir(d);
}

static void save_desktop(void)
{
    char path[192];
    for (int i = 0; i < desk_count; i++)
    {
        desk[i].name[desk[i].name_len] = 0;
        desk[i].exec[desk[i].exec_len] = 0;
        if (!desk[i].name_len || desk[i].name[0] == '.' || strchr(desk[i].name, '/'))
        {
            snprintf(desk_status, sizeof(desk_status), "Names can't be empty, start with . or contain /");
            return;
        }
        for (int k = 0; k < i; k++)
            if (!strcmp(desk[i].name, desk[k].name))
            {
                snprintf(desk_status, sizeof(desk_status), "Two shortcuts are named %s", desk[i].name);
                return;
            }
    }

    mkdir(DESK_DIR, 0755);

    for (int i = 0; i < desk_gone_count; i++)
    {
        snprintf(path, sizeof(path), "%s/%s", DESK_DIR, desk_gone[i]);
        unlink(path);
    }
    for (int i = 0; i < desk_count; i++)
    {
        char file[64];
        snprintf(file, sizeof(file), "%s.app", desk[i].name);
        if (desk[i].file[0] && strcmp(desk[i].file, file))
        {
            snprintf(path, sizeof(path), "%s/%s", DESK_DIR, desk[i].file);
            unlink(path);
        }
    }

    int failed = 0;
    for (int i = 0; i < desk_count; i++)
    {
        desk_entry_t *e = &desk[i];
        snprintf(e->file, sizeof(e->file), "%s.app", e->name);
        snprintf(path, sizeof(path), "%s/%s", DESK_DIR, e->file);
        FILE *fp = fopen(path, "w");
        if (!fp)
        {
            failed = 1;
            continue;
        }
        fprintf(fp, "%s\n%s\n", e->exec, e->icon);
        fclose(fp);
    }
    desk_gone_count = 0;
    snprintf(desk_status, sizeof(desk_status), failed ? "Some shortcuts couldn't be saved" : "Saved");
}

static void render_desktop(nk_harp_t *nh)
{
    struct nk_context *ctx = &nh->ctx;
    int remove = -1;

    zicon_nk_label(ctx, "monitor", ZICON_NK_SMALL, "Desktop Shortcuts", NK_TEXT_LEFT, nk_rgb(230, 232, 235));

    for (int i = 0; i < desk_count; i++)
    {
        desk_entry_t *e = &desk[i];
        int sel = 0;
        for (int k = 1; k < desk_icon_count; k++)
            if (!strcmp(e->icon, desk_icons[k]))
                sel = k;

        nk_layout_row_template_begin(ctx, 28);
        nk_layout_row_template_push_static(ctx, 110);
        nk_layout_row_template_push_dynamic(ctx);
        nk_layout_row_template_push_static(ctx, 130);
        nk_layout_row_template_push_static(ctx, 36);
        nk_layout_row_template_end(ctx);

        nk_edit_string(ctx, NK_EDIT_FIELD, e->name, &e->name_len, (int)sizeof(e->name) - 1, nk_filter_default);
        nk_edit_string(ctx, NK_EDIT_FIELD, e->exec, &e->exec_len, (int)sizeof(e->exec) - 1, nk_filter_default);
        int now = nk_combo(ctx, desk_icon_items, desk_icon_count, sel, 24, nk_vec2(180, 220));
        if (now != sel)
            snprintf(e->icon, sizeof(e->icon), "%s", now ? desk_icons[now] : "");
        if (zicon_nk_button_tip(ctx, "x", ZICON_NK_SMALL, "Remove shortcut"))
            remove = i;
    }

    if (remove >= 0)
    {
        if (desk[remove].file[0] && desk_gone_count < MAX_DESK)
            snprintf(desk_gone[desk_gone_count++], sizeof(desk_gone[0]), "%s", desk[remove].file);
        memmove(&desk[remove], &desk[remove + 1], (size_t)(desk_count - remove - 1) * sizeof(desk[0]));
        desk_count--;
        nk_harp_request_redraw(nh);
    }

    nk_layout_row_template_begin(ctx, 28);
    nk_layout_row_template_push_static(ctx, 36);
    nk_layout_row_template_push_static(ctx, 110);
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_end(ctx);

    if (zicon_nk_button_tip(ctx, "plus", ZICON_NK_SMALL, "Add shortcut") && desk_count < MAX_DESK)
    {
        desk_entry_t *e = &desk[desk_count];
        memset(e, 0, sizeof(*e));
        snprintf(e->name, sizeof(e->name), "App %d", desk_count + 1);
        snprintf(e->exec, sizeof(e->exec), "/bin/");
        e->name_len = (int)strlen(e->name);
        e->exec_len = (int)strlen(e->exec);
        desk_count++;
        nk_harp_request_redraw(nh);
    }
    if (zicon_nk_button_label(ctx, "floppy-disk", ZICON_NK_SMALL, "Save", NK_TEXT_CENTERED))
    {
        save_desktop();
        nk_harp_request_redraw(nh);
    }
    nk_label(ctx, desk_status, NK_TEXT_LEFT);
}
