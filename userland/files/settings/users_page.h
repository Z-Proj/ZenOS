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
    if (user_sel >= user_count)
        user_sel = -1;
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

static void secret_edit(struct nk_context *ctx, const char *label, char *buf, int *len)
{
    char mask[SECRET];
    int old = *len, n = *len;
    memset(mask, '*', (size_t)n);
    nk_layout_row_dynamic(ctx, 26, 2);
    nk_label(ctx, label, NK_TEXT_LEFT);
    nk_edit_string(ctx, NK_EDIT_SIMPLE, mask, &n, SECRET - 1, nk_filter_default);
    if (n > old)
        memcpy(buf + old, mask + old, (size_t)(n - old));
    buf[n] = '\0';
    *len = n;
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

static void render_users(nk_harp_t *nh)
{
    struct nk_context *ctx = &nh->ctx;
    char input[SECRET * 3 + 4];
    if (users_stale)
        users_load();
    struct passwd *me = getpwuid(getuid());
    const char *self = me ? me->pw_name : "";

    nk_layout_row_dynamic(ctx, 18, 1);
    nk_label_colored(ctx, users_status, NK_TEXT_LEFT, nk_rgb(150, 200, 150));

    if (nk_tree_push(ctx, NK_TREE_TAB, "Accounts", NK_MAXIMIZED))
    {
        for (int i = 0; i < user_count; i++)
        {
            char line[220];
            snprintf(line, sizeof(line), "%s%s  -  %s  [%s]", users[i].name, strcmp(users[i].name, self) ? "" : " (you)",
                     users[i].admin ? "Administrator" : "Standard", users[i].groups);
            nk_layout_row_dynamic(ctx, 24, 1);
            nk_bool sel = user_sel == i;
            if (nk_selectable_label(ctx, line, NK_TEXT_LEFT, &sel))
                user_sel = sel ? i : -1;
        }
        nk_tree_pop(ctx);
    }

    if (nk_tree_push(ctx, NK_TREE_TAB, "Change my password", NK_MINIMIZED))
    {
        secret_edit(ctx, "Current password", pw_old, &pw_old_len);
        secret_edit(ctx, "New password", pw_new, &pw_new_len);
        secret_edit(ctx, "Retype new password", pw_again, &pw_again_len);
        nk_layout_row_dynamic(ctx, 26, 1);
        if (nk_button_label(ctx, "Change password") && !users_job.pid && secrets_match(pw_new, pw_again))
        {
            char *av[] = {"/bin/passwd", NULL};
            snprintf(input, sizeof(input), "%s\n%s\n%s\n", pw_old, pw_new, pw_again);
            users_run(av, input, "Password changed.");
            clear_secrets();
        }
        nk_tree_pop(ctx);
    }

    if (user_sel >= 0 && nk_tree_push(ctx, NK_TREE_TAB, "Manage selected account (administrator)", NK_MAXIMIZED))
    {
        user_row_t *u = &users[user_sel];
        nk_layout_row_dynamic(ctx, 26, 2);
        if (nk_button_label(ctx, u->admin ? "Make standard" : "Make administrator"))
            users_admin_run("Change the account type", "/bin/usermod", u->admin ? "-rG" : "-aG", "wheel", u->name, "", "Account type changed. Applies at next login.");
        if (nk_button_label(ctx, "Delete account"))
            users_admin_run("Delete a user account", "/bin/userdel", u->name, NULL, NULL, "", "Account deleted.");
        secret_edit(ctx, "New password", pw_new, &pw_new_len);
        secret_edit(ctx, "Retype new password", pw_again, &pw_again_len);
        nk_layout_row_dynamic(ctx, 26, 1);
        if (nk_button_label(ctx, "Reset password") && secrets_match(pw_new, pw_again))
        {
            snprintf(input, sizeof(input), "%s\n%s\n", pw_new, pw_again);
            users_admin_run("Reset a user's password", "/bin/passwd", u->name, NULL, NULL, input, "Password reset.");
            clear_secrets();
        }
        nk_layout_row_dynamic(ctx, 26, 3);
        nk_edit_string(ctx, NK_EDIT_FIELD, group_name, &group_name_len, sizeof(group_name) - 1, nk_filter_default);
        group_name[group_name_len] = '\0';
        if (nk_button_label(ctx, "Add to group") && z_valid_name(group_name))
            users_admin_run("Add a user to a group", "/bin/usermod", "-aG", group_name, u->name, "", "Group membership changed.");
        if (nk_button_label(ctx, "Remove from group") && z_valid_name(group_name))
            users_admin_run("Remove a user from a group", "/bin/usermod", "-rG", group_name, u->name, "", "Group membership changed.");
        nk_tree_pop(ctx);
    }

    if (nk_tree_push(ctx, NK_TREE_TAB, "Add account (administrator)", NK_MINIMIZED))
    {
        nk_layout_row_dynamic(ctx, 26, 2);
        nk_label(ctx, "Username", NK_TEXT_LEFT);
        nk_edit_string(ctx, NK_EDIT_FIELD, add_name, &add_name_len, sizeof(add_name) - 1, nk_filter_default);
        add_name[add_name_len] = '\0';
        secret_edit(ctx, "Password", add_pass, &add_pass_len);
        secret_edit(ctx, "Retype password", add_again, &add_again_len);
        nk_layout_row_dynamic(ctx, 24, 1);
        nk_checkbox_label(ctx, "Administrator", &add_admin);
        nk_layout_row_dynamic(ctx, 26, 1);
        if (nk_button_label(ctx, "Create account"))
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
        nk_tree_pop(ctx);
    }

    if (nk_tree_push(ctx, NK_TREE_TAB, "Groups (administrator)", NK_MINIMIZED))
    {
        nk_layout_row_dynamic(ctx, 26, 3);
        nk_edit_string(ctx, NK_EDIT_FIELD, group_name, &group_name_len, sizeof(group_name) - 1, nk_filter_default);
        group_name[group_name_len] = '\0';
        if (nk_button_label(ctx, "Create group") && z_valid_name(group_name))
            users_admin_run("Create a group", "/bin/groupadd", group_name, NULL, NULL, "", "Group created.");
        if (nk_button_label(ctx, "Delete group") && z_valid_name(group_name))
            users_admin_run("Delete a group", "/bin/groupdel", group_name, NULL, NULL, "", "Group deleted.");
        nk_tree_pop(ctx);
    }
    memset(input, 0, sizeof(input));
}
