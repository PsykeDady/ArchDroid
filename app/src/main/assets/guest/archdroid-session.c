// ArchDroid: remembers the open programs and reopens them after Android closed everything (tablet
// restarted, app killed). Android cannot save the memory of a Linux session, so this rebuilds it:
//   save    archdroid-session.js (KWin script) reports the windows; here each window's process
//           gives its command line and folder, written to ~/.local/state/archdroid/session
//   reopen  with ARCHDROID_RESTORE=1 (decided by the app: ArchService.startDesktop) the programs of
//           the last saved session start again and the script puts their windows back
// Known programs get help, checked with the real ones killed abruptly:
//   Konsole   one tab per shell, each in its folder (not the running command)
//   Kate      the files in the list Kate itself saves while running
//   Dolphin   the folder in the title (session.sh turns on Dolphin's "full path in title bar")
//   Chromium  --restore-last-session
// Runs inside the session's PRoot, whose /proc/PID/cwd answers with guest paths.
// Build: see build-native.sh.
#include <errno.h>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define NAME "it.archdroid.Session"
#define RESTORE_SECONDS 90 // then missing windows are given up and saving starts
#define SETTLE_SECONDS 10  // fewer windows must last this long: programs may be dying one by one

static GDBusConnection *bus;
static gchar *file, *previous;
static GKeyFile *restoring;    // session being reopened, NULL = none
static gboolean saving;        // off while programs are being reopened
static gchar *latest;          // last report
static guint saved_windows, settle_timer;
static guint next_program;     // launch progress

// ---------------------------------------------------------------- processes

static gchar **command_of(int pid)
{
    gchar *path = g_strdup_printf("/proc/%d/cmdline", pid), *data = NULL;
    gsize size = 0;
    GPtrArray *args = g_ptr_array_new();
    if (g_file_get_contents(path, &data, &size, NULL)) {
        for (gsize i = 0; i < size; i += strlen(data + i) + 1)
            g_ptr_array_add(args, g_strdup(data + i));
        // Chromium pads its rewritten command line with empty strings.
        while (args->len && !*(char *)g_ptr_array_index(args, args->len - 1))
            g_free(g_ptr_array_remove_index(args, args->len - 1));
    }
    g_free(data);
    g_free(path);
    gboolean valid = args->len > 0;
    for (guint i = 0; i < args->len; i++)
        valid = valid && g_utf8_validate(g_ptr_array_index(args, i), -1, NULL);
    g_ptr_array_add(args, NULL);
    gchar **result = (gchar **)g_ptr_array_free(args, FALSE);
    if (!valid)
        g_clear_pointer(&result, g_strfreev);
    return result;
}

static gchar *folder_of(int pid)
{
    gchar *path = g_strdup_printf("/proc/%d/cwd", pid), *target = g_file_read_link(path, NULL);
    g_free(path);
    if (target && (!g_utf8_validate(target, -1, NULL) || !g_file_test(target, G_FILE_TEST_IS_DIR)))
        g_clear_pointer(&target, g_free);
    return target;
}

static int parent_of(int pid)
{
    gchar *path = g_strdup_printf("/proc/%d/stat", pid), *data = NULL;
    int parent = -1;
    if (g_file_get_contents(path, &data, NULL, NULL)) {
        char *end = strrchr(data, ')'); // the name may contain anything
        if (end)
            sscanf(end + 1, " %*c %d", &parent);
    }
    g_free(data);
    g_free(path);
    return parent;
}

static int by_number(gconstpointer a, gconstpointer b) { return *(const int *)a - *(const int *)b; }

// Konsole's shells in the order they were opened: "program\tfolder"
static gchar **shells_of(int terminal)
{
    GArray *pids = g_array_new(FALSE, FALSE, sizeof(int));
    GDir *proc = g_dir_open("/proc", 0, NULL);
    for (const char *name; proc && (name = g_dir_read_name(proc));) {
        int pid = atoi(name);
        if (pid > 0 && parent_of(pid) == terminal)
            g_array_append_val(pids, pid);
    }
    if (proc)
        g_dir_close(proc);
    g_array_sort(pids, by_number);
    GPtrArray *tabs = g_ptr_array_new();
    for (guint i = 0; i < pids->len; i++) {
        int pid = g_array_index(pids, int, i);
        gchar **command = command_of(pid), *folder = folder_of(pid);
        if (command && folder && !strpbrk(folder, "\t\n;")) // ";;" separates fields in Konsole's file
            g_ptr_array_add(tabs, g_strdup_printf("%s\t%s", command[0][0] == '-' ? command[0] + 1 : command[0], folder));
        g_strfreev(command);
        g_free(folder);
    }
    g_array_free(pids, TRUE);
    g_ptr_array_add(tabs, NULL);
    return (gchar **)g_ptr_array_free(tabs, FALSE);
}

static gboolean ignored(const char *app, const char *program)
{
    static const char *never[] = {"plasmashell", "kwin_wayland", "krunner", "kded6", "spectacle", "ksecretd", "kwalletd6",
                                  "org_kde_powerdevil", "Xwayland", "ksmserver-logout-greeter", "polkit-kde-authentication-agent-1"};
    for (gsize i = 0; i < G_N_ELEMENTS(never); i++)
        if (!strcmp(program, never[i]))
            return TRUE;
    // Games are started again from Steam, never behind the user's back.
    return g_str_has_prefix(program, "xdg-desktop-portal") || g_str_has_prefix(app, "steam_app_");
}

static gboolean is_chromium(const char *program)
{
    static const char *names[] = {"chromium", "chrome", "google-chrome", "brave", "vivaldi-bin", "msedge"};
    for (gsize i = 0; i < G_N_ELEMENTS(names); i++)
        if (!strcmp(program, names[i]))
            return TRUE;
    return FALSE;
}

// ---------------------------------------------------------------- saving

static void set_list(GKeyFile *k, const char *group, const char *key, gchar **list)
{
    g_key_file_set_string_list(k, group, key, (const gchar *const *)list, g_strv_length(list));
}

// The folder in Dolphin's title ("/usr/share — Dolphin", "~/x — Dolphin"), or NULL.
static gchar *title_folder(const char *caption)
{
    const char *end = g_strrstr(caption, " — ");
    if (!end)
        return NULL;
    gchar *text = g_strndup(caption, end - caption), *path = NULL;
    if (*text == '/')
        path = g_strdup(text);
    else if (*text == '~' && (!text[1] || text[1] == '/'))
        path = g_strconcat(g_get_home_dir(), text + 1, NULL);
    g_free(text);
    if (path && !g_file_test(path, G_FILE_TEST_IS_DIR))
        g_clear_pointer(&path, g_free);
    return path;
}

static void save(const char *report)
{
    GKeyFile *k = g_key_file_new();
    GHashTable *groups = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free); // pid -> group
    gchar **windows = g_strsplit(report, "\n", -1);
    guint programs = 0, count = 0;
    gboolean complete = TRUE; // FALSE: a program is just dying, keep the session with it for now
    g_key_file_set_integer(k, "Session", "Version", 1);
    for (gchar **w = windows; *w; w++) {
        gchar **f = g_strsplit(*w, "\t", 14);
        int pid = g_strv_length(f) == 14 ? atoi(f[1]) : 0;
        if (pid <= 0) {
            g_strfreev(f);
            continue;
        }
        count++;
        const char *group = g_hash_table_lookup(groups, GINT_TO_POINTER(pid));
        gchar **command = group ? NULL : command_of(pid);
        gchar *program = command ? g_path_get_basename(command[0]) : NULL;
        complete = complete && (group || command);
        if (!group && command && !ignored(f[0], program)) {
            gchar *fresh = g_strdup_printf("Program %u", ++programs), *folder = folder_of(pid);
            g_key_file_set_string(k, fresh, "Program", program);
            if (folder)
                g_key_file_set_string(k, fresh, "Folder", folder);
            if (strstr(command[0], "/Steam/") || !strcmp(f[0], "steam") || !strcmp(f[0], "steamwebhelper")) {
                gchar *steam[] = {"/bin/bash", "/usr/local/lib/archdroid/steam-launch.sh", NULL};
                set_list(k, fresh, "Command", steam);
            } else if (!strcmp(program, "dolphin")) {
                gchar *here = title_folder(f[13]);
                gchar *dolphin[] = {command[0], "--new-window", here, NULL};
                set_list(k, fresh, "Command", dolphin);
                g_free(here);
            } else
                set_list(k, fresh, "Command", command);
            if (!strcmp(program, "konsole")) {
                gchar **tabs = shells_of(pid);
                set_list(k, fresh, "Tabs", tabs);
                g_strfreev(tabs);
            }
            g_hash_table_insert(groups, GINT_TO_POINTER(pid), fresh);
            group = fresh;
            g_free(folder);
        }
        if (group) {
            gchar *key = g_strdup_printf("%u", count); // stacking order, bottom first
            g_key_file_set_string(k, "Windows", key, *w);
            g_free(key);
        }
        g_free(program);
        g_strfreev(command);
        g_strfreev(f);
    }
    static gchar *written;
    gchar *text = g_key_file_to_data(k, NULL, NULL);
    if (complete && g_strcmp0(text, written)) {
        GError *error = NULL;
        // A new file renamed over the old one; private, as command lines may be.
        if (g_file_set_contents_full(file, text, -1, G_FILE_SET_CONTENTS_CONSISTENT, 0600, &error)) {
            g_free(written);
            written = g_strdup(text);
            saved_windows = count;
        } else {
            g_printerr("archdroid-session: %s\n", error->message);
            g_clear_error(&error);
        }
    }
    g_free(text);
    g_strfreev(windows);
    g_hash_table_unref(groups);
    g_key_file_unref(k);
}

static guint lines(const char *text)
{
    guint n = *text ? 1 : 0;
    for (; *text; text++)
        n += *text == '\n';
    return n;
}

static gboolean settled(gpointer data)
{
    settle_timer = 0;
    if (saving && latest)
        save(latest);
    return G_SOURCE_REMOVE;
}

static void updated(void)
{
    if (!saving || !latest)
        return;
    if (lines(latest) < saved_windows) {
        if (!settle_timer)
            settle_timer = g_timeout_add_seconds(SETTLE_SECONDS, settled, NULL);
        return;
    }
    if (settle_timer)
        g_source_remove(settle_timer);
    settle_timer = 0;
    save(latest);
}

// The windows do not change when a shell changes folder: look again now and then.
static gboolean refresh(gpointer data)
{
    if (!settle_timer)
        updated();
    return G_SOURCE_CONTINUE;
}

// ---------------------------------------------------------------- reopening

static void start_saving(void)
{
    if (saving)
        return;
    saving = TRUE;
    g_clear_pointer(&restoring, g_key_file_unref);
    updated();
}

static gboolean give_up(gpointer data)
{
    if (!saving)
        g_print("archdroid-session: some windows did not come back, going on\n");
    start_saving();
    return G_SOURCE_REMOVE;
}

// Files open in Kate, from the most recent of its session files (rewritten while Kate runs).
// They replace the files of the original command line, which may have been closed since.
static void add_kate_files(GPtrArray *args)
{
    gboolean first = TRUE;
    gchar *base = g_build_filename(g_get_user_data_dir(), "kate", NULL);
    gchar *sessions = g_build_filename(base, "sessions", NULL);
    gchar *newest = g_build_filename(base, "anonymous.katesession", NULL);
    GStatBuf st;
    time_t when = g_stat(newest, &st) == 0 ? st.st_mtime : 0;
    GDir *dir = g_dir_open(sessions, 0, NULL);
    for (const char *name; dir && (name = g_dir_read_name(dir));) {
        gchar *path = g_build_filename(sessions, name, NULL);
        if (g_str_has_suffix(name, ".katesession") && g_stat(path, &st) == 0 && st.st_mtime > when) {
            when = st.st_mtime;
            g_free(newest);
            newest = g_strdup(path);
        }
        g_free(path);
    }
    if (dir)
        g_dir_close(dir);
    gchar *text = NULL;
    gboolean document = FALSE;
    if (g_file_get_contents(newest, &text, NULL, NULL)) {
        gchar **all = g_strsplit(text, "\n", -1);
        for (gchar **l = all; *l; l++) {
            if (**l == '[')
                document = g_str_has_prefix(*l, "[Document ");
            else if (document && g_str_has_prefix(*l, "URL=file://")) {
                gchar *raw = g_strcompress(*l + 4), *path = g_filename_from_uri(raw, NULL, NULL);
                if (path && g_file_test(path, G_FILE_TEST_IS_REGULAR)) {
                    if (first)
                        g_ptr_array_set_size(args, 1);
                    first = FALSE;
                    g_ptr_array_add(args, g_strdup(path));
                }
                g_free(path);
                g_free(raw);
            }
        }
        g_strfreev(all);
    }
    g_free(text);
    g_free(newest);
    g_free(sessions);
    g_free(base);
}

// Konsole opens the tabs of the file first, then its own: that one is the last tab (--workdir).
static void konsole_command(GPtrArray *args, gchar **tabs, guint number)
{
    g_ptr_array_set_size(args, 1);
    if (!tabs || !*tabs)
        return;
    guint count = g_strv_length(tabs);
    gchar **last = g_strsplit(tabs[count - 1], "\t", 2);
    g_ptr_array_add(args, g_strdup("--workdir"));
    g_ptr_array_add(args, g_strdup(last[1] ? last[1] : "/"));
    g_strfreev(last);
    if (count == 1)
        return;
    GString *text = g_string_new(NULL);
    for (guint i = 0; i < count - 1; i++) {
        gchar **f = g_strsplit(tabs[i], "\t", 2);
        if (!f[0] || !f[1]) {
            g_strfreev(f);
            continue;
        }
        gchar *title = g_path_get_basename(f[1]);
        g_string_append_printf(text, "title: %s;;workdir: %s;;command: %s\n", title, f[1], f[0]);
        g_free(title);
        g_strfreev(f);
    }
    gchar *path = g_strdup_printf("%s/konsole-tabs-%u", g_get_user_runtime_dir(), number);
    if (g_file_set_contents(path, text->str, -1, NULL)) {
        g_ptr_array_add(args, g_strdup("--tabs-from-file"));
        g_ptr_array_add(args, g_strdup(path));
    }
    g_free(path);
    g_string_free(text, TRUE);
}

static void own_session(gpointer data) { setsid(); }

static gboolean launch_next(gpointer data)
{
    if (!restoring)
        return G_SOURCE_REMOVE;
    gchar *group = g_strdup_printf("Program %u", ++next_program);
    if (!g_key_file_has_group(restoring, group)) {
        g_free(group);
        return G_SOURCE_REMOVE;
    }
    gchar *program = g_key_file_get_string(restoring, group, "Program", NULL);
    gchar *folder = g_key_file_get_string(restoring, group, "Folder", NULL);
    gchar **command = g_key_file_get_string_list(restoring, group, "Command", NULL, NULL);
    gchar **tabs = g_key_file_get_string_list(restoring, group, "Tabs", NULL, NULL);
    if (program && command && *command) {
        GPtrArray *args = g_ptr_array_new_with_free_func(g_free);
        gboolean restore = FALSE;
        for (gchar **a = command; *a; a++) {
            restore = restore || !strcmp(*a, "--restore-last-session");
            g_ptr_array_add(args, g_strdup(*a));
        }
        if (!strcmp(program, "konsole"))
            konsole_command(args, tabs, next_program);
        else if (!strcmp(program, "kate"))
            add_kate_files(args);
        else if (is_chromium(program) && !restore)
            g_ptr_array_insert(args, 1, g_strdup("--restore-last-session"));
        g_ptr_array_add(args, NULL);
        GError *error = NULL;
        gboolean ok = g_spawn_async(folder && g_file_test(folder, G_FILE_TEST_IS_DIR) ? folder : g_get_home_dir(),
                                    (gchar **)args->pdata, NULL,
                                    G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
                                    own_session, NULL, NULL, &error);
        g_print("archdroid-session: %s %s%s\n", ok ? "reopened" : "cannot reopen", program, ok ? "" : error->message);
        g_clear_error(&error);
        g_ptr_array_unref(args);
    }
    g_strfreev(tabs);
    g_strfreev(command);
    g_free(folder);
    g_free(program);
    g_free(group);
    return G_SOURCE_CONTINUE;
}

static gchar *pending_windows(void)
{
    GString *text = g_string_new(NULL);
    gchar **keys = restoring ? g_key_file_get_keys(restoring, "Windows", NULL, NULL) : NULL;
    for (gchar **k = keys; k && *k; k++) {
        gchar *line = g_key_file_get_string(restoring, "Windows", *k, NULL);
        if (line)
            g_string_append_printf(text, "%s%s", text->len ? "\n" : "", line);
        g_free(line);
    }
    g_strfreev(keys);
    return g_string_free(text, FALSE);
}

// ---------------------------------------------------------------- D-Bus

static const char xml[] =
    "<node><interface name='" NAME "'>"
    "<method name='Pending'><arg type='s' direction='out'/></method>"
    "<method name='Update'><arg type='i' direction='in'/><arg type='s' direction='in'/></method>"
    "</interface></node>";

static void method_call(GDBusConnection *c, const gchar *sender, const gchar *path, const gchar *iface,
                        const gchar *method, GVariant *params, GDBusMethodInvocation *inv, gpointer data)
{
    if (!strcmp(method, "Pending")) {
        gchar *text = pending_windows();
        gboolean any = *text != 0;
        g_dbus_method_invocation_return_value(inv, g_variant_new("(s)", text));
        g_free(text);
        if (any) {
            // One at a time: starting everything together makes each of them slower.
            g_timeout_add(1500, launch_next, NULL);
            g_timeout_add_seconds(RESTORE_SECONDS, give_up, NULL);
        } else
            start_saving();
        return;
    }
    int missing;
    const char *text;
    g_variant_get(params, "(i&s)", &missing, &text);
    g_free(latest);
    latest = g_strdup(text);
    g_dbus_method_invocation_return_value(inv, NULL);
    if (!saving && !missing) {
        g_print("archdroid-session: all windows are back\n");
        start_saving();
    } else
        updated();
}
static const GDBusInterfaceVTable vtable = {method_call, NULL, NULL};

static GVariant *kwin(const char *path, const char *iface, const char *method, GVariant *params, GError **error)
{
    return g_dbus_connection_call_sync(bus, "org.kde.KWin", path, iface, method, params, NULL, G_DBUS_CALL_FLAGS_NONE, 10000, NULL, error);
}

static void on_name(GDBusConnection *connection, const gchar *name, gpointer data)
{
    GError *error = NULL;
    GVariant *result = kwin("/Scripting", "org.kde.kwin.Scripting", "loadScript", g_variant_new("(ss)", data, "archdroid-session"), &error);
    int id = -1;
    if (result) {
        g_variant_get(result, "(i)", &id);
        g_variant_unref(result);
    }
    if (id >= 0) {
        gchar *path = g_strdup_printf("/Scripting/Script%d", id);
        result = kwin(path, "org.kde.kwin.Script", "run", NULL, &error);
        g_clear_pointer(&result, g_variant_unref);
        g_free(path);
    }
    if (id < 0 || error) {
        g_printerr("archdroid-session: KWin script not loaded: %s\n", error ? error->message : "refused");
        exit(1);
    }
}

static void on_bus(GDBusConnection *connection, const gchar *name, gpointer data)
{
    bus = connection;
    GDBusNodeInfo *node = g_dbus_node_info_new_for_xml(xml, NULL);
    g_dbus_connection_register_object(bus, "/Session", node->interfaces[0], &vtable, NULL, NULL, NULL);
}

static void on_lost(GDBusConnection *connection, const gchar *name, gpointer data) { exit(connection ? 1 : 0); }

int main(int argc, char **argv)
{
    if (argc != 2)
        return 2;
    setvbuf(stdout, NULL, _IOLBF, 0);
    gchar *dir = g_build_filename(g_get_user_state_dir(), "archdroid", NULL);
    g_mkdir_with_parents(dir, 0700);
    file = g_build_filename(dir, "session", NULL);
    previous = g_build_filename(dir, "session.previous", NULL);
    if (g_file_test(file, G_FILE_TEST_EXISTS))
        g_rename(file, previous); // kept in case reopening goes wrong
    if (!g_strcmp0(g_getenv("ARCHDROID_RESTORE"), "1")) {
        restoring = g_key_file_new();
        GError *error = NULL;
        if (!g_key_file_load_from_file(restoring, previous, G_KEY_FILE_NONE, &error)) {
            g_printerr("archdroid-session: nothing to reopen: %s\n", error->message);
            g_clear_error(&error);
            g_clear_pointer(&restoring, g_key_file_unref);
        }
    }
    g_unsetenv("ARCHDROID_RESTORE");
    g_bus_own_name(G_BUS_TYPE_SESSION, NAME, G_BUS_NAME_OWNER_FLAGS_NONE, on_bus, on_name, on_lost, argv[1], NULL);
    g_timeout_add_seconds(20, refresh, NULL);
    g_main_loop_run(g_main_loop_new(NULL, FALSE));
    return 0;
}
