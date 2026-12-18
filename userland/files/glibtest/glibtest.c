#include <glib.h>
#include <gio/gio.h>
#include <stdio.h>
#include <string.h>

static int failures;

#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static gint ticks;
static GMainLoop *loop;

static gboolean on_tick(gpointer d)
{
    (void)d;
    if (++ticks >= 5) {
        g_main_loop_quit(loop);
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

static gint counter;
static GMutex lock;

static gpointer worker(gpointer d)
{
    for (int i = 0; i < 20000; i++) {
        g_mutex_lock(&lock);
        counter++;
        g_mutex_unlock(&lock);
    }
    return d;
}

static void test_strings(void)
{
    gchar *s = g_strdup_printf("%s-%d", "zen", 42);
    CHECK(g_strcmp0(s, "zen-42") == 0);
    gchar **parts = g_strsplit("a,b,c", ",", -1);
    CHECK(g_strv_length(parts) == 3);
    g_strfreev(parts);
    g_free(s);
    GString *gs = g_string_new("x");
    for (int i = 0; i < 1000; i++)
        g_string_append_c(gs, 'y');
    CHECK(gs->len == 1001);
    g_string_free(gs, TRUE);
}

static void test_containers(void)
{
    GHashTable *h = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    for (int i = 0; i < 500; i++)
        g_hash_table_insert(h, g_strdup_printf("k%d", i), GINT_TO_POINTER(i));
    CHECK(g_hash_table_size(h) == 500);
    CHECK(GPOINTER_TO_INT(g_hash_table_lookup(h, "k123")) == 123);
    g_hash_table_destroy(h);
    GQueue *q = g_queue_new();
    g_queue_push_tail(q, GINT_TO_POINTER(1));
    g_queue_push_tail(q, GINT_TO_POINTER(2));
    CHECK(GPOINTER_TO_INT(g_queue_pop_head(q)) == 1);
    g_queue_free(q);
}

static void test_regex(void)
{
    GError *err = NULL;
    GRegex *re = g_regex_new("^(\\w+)@(\\w+)\\.org$", 0, 0, &err);
    CHECK(re != NULL);
    if (!re)
        return;
    GMatchInfo *mi;
    CHECK(g_regex_match(re, "zen@zenos.org", 0, &mi));
    gchar *w = g_match_info_fetch(mi, 2);
    CHECK(g_strcmp0(w, "zenos") == 0);
    g_free(w);
    g_match_info_free(mi);
    g_regex_unref(re);
}

static void test_threads(void)
{
    GThread *t[4];
    for (int i = 0; i < 4; i++)
        t[i] = g_thread_new("w", worker, NULL);
    for (int i = 0; i < 4; i++)
        g_thread_join(t[i]);
    CHECK(counter == 80000);
}

static void test_mainloop(void)
{
    loop = g_main_loop_new(NULL, FALSE);
    g_timeout_add(10, on_tick, NULL);
    g_main_loop_run(loop);
    CHECK(ticks == 5);
    g_main_loop_unref(loop);
}

static void test_gio(void)
{
    GError *err = NULL;
    GFile *root = g_file_new_for_path("/");
    GFileEnumerator *en = g_file_enumerate_children(root, "standard::name", 0, NULL, &err);
    CHECK(en != NULL);
    int n = 0;
    if (en) {
        GFileInfo *info;
        while ((info = g_file_enumerator_next_file(en, NULL, NULL))) {
            n++;
            g_object_unref(info);
        }
        g_object_unref(en);
    }
    CHECK(n > 0);
    g_clear_error(&err);
    GFile *f = g_file_new_for_path("/tmp/glibtest.txt");
    CHECK(g_file_replace_contents(f, "hello", 5, NULL, FALSE, G_FILE_CREATE_NONE, NULL, NULL, &err));
    g_clear_error(&err);
    gchar *data = NULL;
    gsize len = 0;
    CHECK(g_file_load_contents(f, NULL, &data, &len, NULL, &err));
    CHECK(len == 5 && data && memcmp(data, "hello", 5) == 0);
    g_free(data);
    g_object_unref(f);
    g_object_unref(root);

    GInputStream *ms = g_memory_input_stream_new_from_data("abc", 3, NULL);
    char buf[8];
    CHECK(g_input_stream_read(ms, buf, sizeof buf, NULL, NULL) == 3);
    g_object_unref(ms);
}

int main(void)
{
    test_strings();
    test_containers();
    test_regex();
    test_threads();
    test_mainloop();
    test_gio();
    printf(failures ? "glibtest: FAIL (%d)\n" : "glibtest: PASS\n", failures);
    return failures != 0;
}
