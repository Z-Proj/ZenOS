#include <grp.h>
#include <pwd.h>
#include <zauth.h>
#include <zrun.h>

#define MAX_USERS 16
#define SECRET 128

typedef struct
{
    char name[32];
    char groups[128];
    int admin;
} user_row_t;

static user_row_t users[MAX_USERS];
static int user_count, user_sel = -1, users_stale = 1;
static char users_status[160];
static zrun_t users_job;
static char users_tmp[32];
static char *users_done_msg;

static char pw_old[SECRET], pw_new[SECRET], pw_again[SECRET], add_pass[SECRET], add_again[SECRET];
static int pw_old_len, pw_new_len, pw_again_len, add_pass_len, add_again_len;
static char add_name[32], group_name[32];
static int add_name_len, group_name_len, add_admin;

static void users_load(void)
{
    struct passwd *pw;
    struct group *g;
    char keep[32] = "";
    if (user_sel >= 0 && user_sel < user_count)
        snprintf(keep, sizeof(keep), "%s", users[user_sel].name);
    user_count = 0;
    setpwent();
    while (user_count < MAX_USERS && (pw = getpwent()))
    {
        if (pw->pw_uid < 1000)
            continue;
        user_row_t *u = &users[user_count++];
        memset(u, 0, sizeof(*u));
        snprintf(u->name, sizeof(u->name), "%s", pw->pw_name);
    }
    endpwent();
    setgrent();
    while ((g = getgrent()))
        for (char **m = g->gr_mem; *m; m++)
            for (int i = 0; i < user_count; i++)
                if (!strcmp(users[i].name, *m))
                {
                    size_t l = strlen(users[i].groups);
                    snprintf(users[i].groups + l, sizeof(users[i].groups) - l, "%s%s", l ? ", " : "", g->gr_name);
                    if (!strcmp(g->gr_name, "wheel"))
                        users[i].admin = 1;
                }
    endgrent();
    user_sel = -1;
    for (int i = 0; i < user_count; i++)
        if (*keep && !strcmp(users[i].name, keep))
            user_sel = i;
    users_stale = 0;
}

static void users_run(char *const argv[], const char *input, char *ok_msg)
{
    if (users_job.pid)
        return;
    users_done_msg = ok_msg;
    if (zrun_start(&users_job, argv, input, strlen(input)))
        snprintf(users_status, sizeof(users_status), "Could not start %s.", argv[0]);
    else
        snprintf(users_status, sizeof(users_status), "Waiting...");
}

static void users_admin_run(const char *what, const char *cmd, const char *a1, const char *a2, const char *a3, const char *input, char *ok_msg)
{
    char *av[] = {"/bin/uac", "-d", (char *)what, "--", (char *)cmd, (char *)a1, (char *)a2, (char *)a3, NULL};
    users_run(av, input, ok_msg);
}

static int users_poll(void)
{
    if (!users_job.pid)
        return 0;
    char msg[160];
    int rc = zrun_poll(&users_job, msg, sizeof(msg));
    if (rc < 0)
        return 0;
    if (rc == 0)
        snprintf(users_status, sizeof(users_status), "%s", users_done_msg);
    else if (rc == ZRUN_CANCELLED)
        snprintf(users_status, sizeof(users_status), "Cancelled.");
    else
        snprintf(users_status, sizeof(users_status), "Failed: %s", msg);
    if (users_tmp[0])
    {
        unlink(users_tmp);
        users_tmp[0] = '\0';
    }
    users_stale = 1;
    return 1;
}

static int users_tab, delete_armed = -1;

static void secret_edit(struct nk_context *ctx, const char *label, char *buf, int *len)
{
    char mask[SECRET];
    int old = *len, n = *len;
    memset(mask, '*', (size_t)n);
    nk_layout_row_template_begin(ctx, 30);
    nk_layout_row_template_push_static(ctx, 150);
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_end(ctx);
    nk_label_colored(ctx, label, NK_TEXT_LEFT, nk_rgb(160, 165, 175));
    nk_edit_string(ctx, NK_EDIT_SIMPLE, mask, &n, SECRET - 1, nk_filter_default);
    if (n > old)
        memcpy(buf + old, mask + old, (size_t)(n - old));
    buf[n] = '\0';
    *len = n;
}

static void name_edit(struct nk_context *ctx, const char *label, char *buf, int *len)
{
    nk_layout_row_template_begin(ctx, 30);
    nk_layout_row_template_push_static(ctx, 150);
    nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_end(ctx);
    nk_label_colored(ctx, label, NK_TEXT_LEFT, nk_rgb(160, 165, 175));
    nk_edit_string(ctx, NK_EDIT_FIELD, buf, len, 31, nk_filter_default);
    buf[*len] = '\0';
}

static int secrets_match(const char *a, const char *b)
{
    if (*a && !strcmp(a, b))
        return 1;
    snprintf(users_status, sizeof(users_status), "Passwords are empty or do not match.");
    return 0;
}

static void clear_secrets(void)
{
    memset(pw_old, 0, SECRET);
    memset(pw_new, 0, SECRET);
    memset(pw_again, 0, SECRET);
    memset(add_pass, 0, SECRET);
    memset(add_again, 0, SECRET);
    pw_old_len = pw_new_len = pw_again_len = add_pass_len = add_again_len = 0;
}

static void users_text(struct nk_context *ctx, const struct nk_user_font *f, float x, float y, float w, const char *s, struct nk_color fg)
{
    nk_draw_text(nk_window_get_canvas(ctx), nk_rect(x, y, w, f->height + 4), s, (int)strlen(s), f, nk_rgba(0, 0, 0, 0), fg);
}

static int user_card(struct nk_context *ctx, const user_row_t *u, const char *self, int selected)
{
    static const unsigned char tint[5][3] = {{76, 137, 255}, {168, 120, 255}, {255, 159, 67}, {46, 204, 137}, {255, 99, 112}};
    struct nk_rect r;
    nk_layout_row_dynamic(ctx, 52, 1);
    int hover = nk_widget_is_hovered(ctx);
    int click = nk_widget_is_mouse_clicked(ctx, NK_BUTTON_LEFT);
    if (!nk_widget(&r, ctx))
        return 0;
    struct nk_command_buffer *cv = nk_window_get_canvas(ctx);
    const struct nk_user_font *f = ctx->style.font;
    const unsigned char *t = tint[(unsigned char)u->name[0] % 5];
    nk_fill_rect(cv, r, 12, selected ? nk_rgba(76, 137, 255, 70) : hover ? nk_rgb(34, 37, 44) : nk_rgb(20, 22, 26));
    nk_fill_circle(cv, nk_rect(r.x + 10, r.y + 8, 36, 36), nk_rgb(t[0], t[1], t[2]));
    char initial[2] = {(char)(u->name[0] >= 'a' && u->name[0] <= 'z' ? u->name[0] - 32 : u->name[0]), '\0'};
    float iw = f->width(f->userdata, f->height, initial, 1);
    users_text(ctx, f, r.x + 28 - iw / 2, r.y + 26 - f->height / 2, iw + 4, initial, nk_rgb(255, 255, 255));
    char title[64];
    snprintf(title, sizeof(title), "%s%s", u->name, strcmp(u->name, self) ? "" : "  (you)");
    users_text(ctx, f, r.x + 58, r.y + 8, r.w - 180, title, nk_rgb(240, 242, 245));
    users_text(ctx, f, r.x + 58, r.y + 28, r.w - 180, *u->groups ? u->groups : "no extra groups", nk_rgb(140, 145, 155));
    const char *role = u->admin ? "Admin" : "Standard";
    float rw = f->width(f->userdata, f->height, role, (int)strlen(role));
    struct nk_rect pill = nk_rect(r.x + r.w - rw - 36, r.y + 14, rw + 22, 24);
    nk_fill_rect(cv, pill, 12, u->admin ? nk_rgba(255, 205, 70, 45) : nk_rgb(44, 48, 56));
    users_text(ctx, f, pill.x + 11, pill.y + 12 - f->height / 2, rw + 4, role, u->admin ? nk_rgb(255, 215, 100) : nk_rgb(190, 195, 205));
    return click;
}

static void render_users(nk_harp_t *nh)
{
    struct nk_context *ctx = &nh->ctx;
    char input[SECRET * 3 + 4];
    if (users_stale)
        users_load();
    struct passwd *me = getpwuid(getuid());
    const char *self = me ? me->pw_name : "";
    struct nk_color fg = nk_rgb(230, 232, 235);

    nk_layout_row_dynamic(ctx, 24, 1);
    zicon_nk_label(ctx, "user", ZICON_NK_SMALL, "Users & Groups", NK_TEXT_LEFT, fg);
    if (users_status[0])
    {
        nk_layout_row_dynamic(ctx, 20, 1);
        nk_label_colored(ctx, users_status, NK_TEXT_LEFT, nk_rgb(150, 200, 150));
    }

    for (int i = 0; i < user_count; i++)
        if (user_card(ctx, &users[i], self, user_sel == i))
        {
            user_sel = user_sel == i ? -1 : i;
            users_tab = user_sel < 0 ? 0 : 1;
            delete_armed = -1;
            clear_secrets();
        }

    static const char *icons[] = {"key", "user", "plus", "shield"};
    static const char *tabs[] = {"Password", "Manage", "Add", "Groups"};
    nk_layout_row_dynamic(ctx, 10, 1);
    nk_spacing(ctx, 1);
    nk_layout_row_dynamic(ctx, 32, 4);
    for (int i = 0; i < 4; i++)
    {
        struct nk_style_button keep = ctx->style.button;
        if (users_tab == i)
            ctx->style.button.normal = ctx->style.button.hover = nk_style_item_color(nk_rgb(76, 137, 255));
        if (zicon_nk_button_label(ctx, icons[i], ZICON_NK_SMALL, tabs[i], NK_TEXT_CENTERED))
        {
            users_tab = i;
            delete_armed = -1;
            clear_secrets();
        }
        ctx->style.button = keep;
    }
    nk_layout_row_dynamic(ctx, 6, 1);
    nk_spacing(ctx, 1);

    if (users_tab == 0)
    {
        secret_edit(ctx, "Current password", pw_old, &pw_old_len);
        secret_edit(ctx, "New password", pw_new, &pw_new_len);
        secret_edit(ctx, "Retype new password", pw_again, &pw_again_len);
        nk_layout_row_dynamic(ctx, 32, 1);
        if (zicon_nk_button_label(ctx, "check", ZICON_NK_SMALL, "Change password", NK_TEXT_CENTERED) && !users_job.pid && secrets_match(pw_new, pw_again))
        {
            char *av[] = {"/bin/passwd", NULL};
            snprintf(input, sizeof(input), "%s\n%s\n%s\n", pw_old, pw_new, pw_again);
            users_run(av, input, "Password changed.");
            clear_secrets();
        }
    }
    else if (users_tab == 1 && user_sel < 0)
    {
        nk_layout_row_dynamic(ctx, 24, 1);
        nk_label_colored(ctx, "Pick an account above to manage it.", NK_TEXT_CENTERED, nk_rgb(160, 165, 175));
    }
    else if (users_tab == 1)
    {
        user_row_t *u = &users[user_sel];
        nk_layout_row_dynamic(ctx, 32, 2);
        if (zicon_nk_button_label(ctx, "shield", ZICON_NK_SMALL, u->admin ? "Make standard" : "Make administrator", NK_TEXT_CENTERED))
            users_admin_run("Change the account type", "/bin/usermod", u->admin ? "-rG" : "-aG", "wheel", u->name, "", "Account type changed. Applies at next login.");
        if (zicon_nk_button_label(ctx, "trash", ZICON_NK_SMALL, delete_armed == user_sel ? "Click again to delete" : "Delete account", NK_TEXT_CENTERED))
        {
            if (delete_armed == user_sel)
            {
                users_admin_run("Delete a user account", "/bin/userdel", u->name, NULL, NULL, "", "Account deleted.");
                delete_armed = -1;
            }
            else
                delete_armed = user_sel;
        }
        secret_edit(ctx, "New password", pw_new, &pw_new_len);
        secret_edit(ctx, "Retype new password", pw_again, &pw_again_len);
        nk_layout_row_dynamic(ctx, 32, 1);
        if (zicon_nk_button_label(ctx, "key", ZICON_NK_SMALL, "Reset password", NK_TEXT_CENTERED) && secrets_match(pw_new, pw_again))
        {
            snprintf(input, sizeof(input), "%s\n%s\n", pw_new, pw_again);
            users_admin_run("Reset a user's password", "/bin/passwd", u->name, NULL, NULL, input, "Password reset.");
            clear_secrets();
        }
        name_edit(ctx, "Group", group_name, &group_name_len);
        nk_layout_row_dynamic(ctx, 32, 2);
        if (zicon_nk_button_label(ctx, "plus", ZICON_NK_SMALL, "Add to group", NK_TEXT_CENTERED) && z_valid_name(group_name))
            users_admin_run("Add a user to a group", "/bin/usermod", "-aG", group_name, u->name, "", "Group membership changed.");
        if (zicon_nk_button_label(ctx, "x", ZICON_NK_SMALL, "Remove from group", NK_TEXT_CENTERED) && z_valid_name(group_name))
            users_admin_run("Remove a user from a group", "/bin/usermod", "-rG", group_name, u->name, "", "Group membership changed.");
    }
    else if (users_tab == 2)
    {
        name_edit(ctx, "Username", add_name, &add_name_len);
        secret_edit(ctx, "Password", add_pass, &add_pass_len);
        secret_edit(ctx, "Retype password", add_again, &add_again_len);
        nk_layout_row_dynamic(ctx, 24, 1);
        nk_checkbox_label(ctx, "Administrator", &add_admin);
        nk_layout_row_dynamic(ctx, 32, 1);
        if (zicon_nk_button_label(ctx, "plus", ZICON_NK_SMALL, "Create account", NK_TEXT_CENTERED))
        {
            if (!z_valid_name(add_name))
                snprintf(users_status, sizeof(users_status), "Invalid username.");
            else if (secrets_match(add_pass, add_again))
            {
                snprintf(input, sizeof(input), "%s\n%s\n", add_pass, add_again);
                users_admin_run("Create a user account", "/bin/useradd", add_admin ? "-G" : add_name,
                                add_admin ? "wheel" : NULL, add_admin ? add_name : NULL, input, "Account created.");
                clear_secrets();
            }
        }
    }
    else
    {
        name_edit(ctx, "Group name", group_name, &group_name_len);
        nk_layout_row_dynamic(ctx, 32, 2);
        if (zicon_nk_button_label(ctx, "plus", ZICON_NK_SMALL, "Create group", NK_TEXT_CENTERED) && z_valid_name(group_name))
            users_admin_run("Create a group", "/bin/groupadd", group_name, NULL, NULL, "", "Group created.");
        if (zicon_nk_button_label(ctx, "trash", ZICON_NK_SMALL, "Delete group", NK_TEXT_CENTERED) && z_valid_name(group_name))
            users_admin_run("Delete a group", "/bin/groupdel", group_name, NULL, NULL, "", "Group deleted.");
    }
    memset(input, 0, sizeof(input));
}
