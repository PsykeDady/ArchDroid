// ArchDroid: minimal org.freedesktop.UPower service for Plasma (Solid's UPower backend
// -> battery applet), fed by the Android app.
//
// upowerd cannot run in the guest (no udev; /sys/class/power_supply is SELinux-denied
// to apps). The app writes the Android battery state (BatteryManager) as key=value
// lines to ARCHDROID_BATTERY_FILE; this service polls it and exports, on the system bus:
//   /org/freedesktop/UPower                         org.freedesktop.UPower
//   /org/freedesktop/UPower/devices/battery_BAT0    battery
//   /org/freedesktop/UPower/devices/line_power_AC   charger
//   /org/freedesktop/UPower/devices/DisplayDevice   composite (as upowerd)
// Interfaces come from upower's own introspection XML (/usr/share/dbus-1/interfaces),
// so signatures match the real daemon. Build: see build-native.sh.
#include <gio/gio.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define IFACE_DIR "/usr/share/dbus-1/interfaces/"
#define UPOWER_PATH "/org/freedesktop/UPower"
#define BATTERY_PATH UPOWER_PATH "/devices/battery_BAT0"
#define AC_PATH UPOWER_PATH "/devices/line_power_AC"
#define DISPLAY_PATH UPOWER_PATH "/devices/DisplayDevice"
#define POLL_SECONDS 5

// upower enums
enum { TYPE_LINE_POWER = 1, TYPE_BATTERY = 2 };
enum { STATE_UNKNOWN = 0, STATE_CHARGING, STATE_DISCHARGING, STATE_EMPTY, STATE_FULLY_CHARGED, STATE_PENDING_CHARGE };
enum { WARNING_NONE = 1, WARNING_LOW = 3, WARNING_CRITICAL = 4 };
enum { TECH_UNKNOWN = 0, TECH_LITHIUM_ION = 1, TECH_LITHIUM_POLYMER = 2 };

struct battery {
    gboolean valid, present, plugged;
    double percentage, temperature, voltage;
    double energy, energy_full, energy_rate; // Wh, Wh, W
    gint64 time_to_empty, time_to_full;      // s
    guint32 state, technology;
    guint64 update_time;
};

static struct battery B;
static GDBusConnection *bus;
static GDBusNodeInfo *upower_info, *device_info;
static const char *battery_file;
static time_t file_mtime;
static ino_t file_ino; // the app replaces the file by rename

// ---------------------------------------------------------------- input

static void parse(const char *text, struct battery *b)
{
    memset(b, 0, sizeof(*b));
    b->present = TRUE;
    double charge_uah = 0, full_uah = 0, current_ua = 0, ttf = -1;
    char status[32] = "", tech[32] = "";
    gchar **lines = g_strsplit(text, "\n", -1);
    for (gchar **l = lines; *l; l++) {
        char *eq = strchr(*l, '=');
        if (!eq)
            continue;
        *eq = 0;
        const char *k = *l, *v = eq + 1;
        if (!strcmp(k, "level"))
            b->percentage = g_ascii_strtod(v, NULL), b->valid = TRUE;
        else if (!strcmp(k, "status"))
            g_strlcpy(status, v, sizeof(status));
        else if (!strcmp(k, "plugged"))
            b->plugged = atoi(v) != 0;
        else if (!strcmp(k, "present"))
            b->present = atoi(v) != 0;
        else if (!strcmp(k, "temperature"))
            b->temperature = g_ascii_strtod(v, NULL);
        else if (!strcmp(k, "voltage"))
            b->voltage = g_ascii_strtod(v, NULL);
        else if (!strcmp(k, "technology"))
            g_strlcpy(tech, v, sizeof(tech));
        else if (!strcmp(k, "charge_uah"))
            charge_uah = g_ascii_strtod(v, NULL);
        else if (!strcmp(k, "full_uah"))
            full_uah = g_ascii_strtod(v, NULL);
        else if (!strcmp(k, "current_ua"))
            current_ua = g_ascii_strtod(v, NULL);
        else if (!strcmp(k, "time_to_full_s"))
            ttf = g_ascii_strtod(v, NULL);
    }
    g_strfreev(lines);
    b->percentage = CLAMP(b->percentage, 0, 100);
    if (!strcmp(status, "charging"))
        b->state = STATE_CHARGING;
    else if (!strcmp(status, "discharging"))
        b->state = STATE_DISCHARGING;
    else if (!strcmp(status, "full"))
        b->state = STATE_FULLY_CHARGED;
    else if (!strcmp(status, "not_charging"))
        b->state = STATE_PENDING_CHARGE;
    else
        b->state = STATE_UNKNOWN;
    if (b->state == STATE_DISCHARGING && b->percentage <= 0)
        b->state = STATE_EMPTY;
    b->technology = g_ascii_strcasecmp(tech, "Li-ion") == 0 ? TECH_LITHIUM_ION
                    : g_ascii_strcasecmp(tech, "Li-poly") == 0 ? TECH_LITHIUM_POLYMER
                                                                : TECH_UNKNOWN;
    double volts = b->voltage > 0 ? b->voltage : 3.85; // nominal Li-ion if unknown
    if (full_uah <= 0 && charge_uah > 0 && b->percentage > 0)
        full_uah = charge_uah * 100 / b->percentage;
    b->energy = charge_uah / 1e6 * volts;
    b->energy_full = full_uah / 1e6 * volts;
    b->energy_rate = fabs(current_ua) / 1e6 * volts;
    if (b->state == STATE_DISCHARGING && b->energy_rate > 0.05 && b->energy > 0)
        b->time_to_empty = (gint64)(b->energy / b->energy_rate * 3600);
    if (b->state == STATE_CHARGING) {
        if (ttf > 0)
            b->time_to_full = (gint64)ttf;
        else if (b->energy_rate > 0.05 && b->energy_full > b->energy)
            b->time_to_full = (gint64)((b->energy_full - b->energy) / b->energy_rate * 3600);
    }
    b->update_time = (guint64)g_get_real_time() / G_USEC_PER_SEC;
}

// ---------------------------------------------------------------- properties

static guint32 warning_level(void)
{
    if (B.state != STATE_DISCHARGING && B.state != STATE_EMPTY)
        return WARNING_NONE;
    return B.percentage <= 5 ? WARNING_CRITICAL : B.percentage <= 10 ? WARNING_LOW : WARNING_NONE;
}

static const char *icon_name(void)
{
    static char icon[64];
    const char *level = B.percentage < 10 ? "empty" : B.percentage < 20 ? "caution" : B.percentage < 40 ? "low"
                        : B.percentage < 80 ? "good" : "full";
    if (B.state == STATE_FULLY_CHARGED)
        return "battery-full-charged-symbolic";
    snprintf(icon, sizeof(icon), "battery-%s%s-symbolic", level, B.state == STATE_CHARGING ? "-charging" : "");
    return icon;
}

static GVariant *device_property(const char *path, const char *name)
{
    const gboolean ac = !strcmp(path, AC_PATH), display = !strcmp(path, DISPLAY_PATH);
    if (!strcmp(name, "NativePath"))
        return g_variant_new_string(ac ? "AC" : display ? "" : "BAT0");
    if (!strcmp(name, "Vendor") || !strcmp(name, "Serial"))
        return g_variant_new_string("");
    if (!strcmp(name, "Model"))
        return g_variant_new_string(ac || display ? "" : "Android battery");
    if (!strcmp(name, "UpdateTime"))
        return g_variant_new_uint64(B.update_time);
    if (!strcmp(name, "Type"))
        return g_variant_new_uint32(ac ? TYPE_LINE_POWER : TYPE_BATTERY);
    if (!strcmp(name, "PowerSupply"))
        return g_variant_new_boolean(TRUE);
    if (!strcmp(name, "Online"))
        return g_variant_new_boolean(ac && B.plugged);
    if (!strcmp(name, "IsPresent"))
        return g_variant_new_boolean(!ac && B.valid && B.present);
    if (!strcmp(name, "IsRechargeable"))
        return g_variant_new_boolean(!ac);
    if (ac) // the remaining properties describe a battery
        goto zero;
    if (!strcmp(name, "Energy"))
        return g_variant_new_double(B.energy);
    if (!strcmp(name, "EnergyFull") || !strcmp(name, "EnergyFullDesign"))
        return g_variant_new_double(B.energy_full);
    if (!strcmp(name, "EnergyRate"))
        return g_variant_new_double(B.energy_rate);
    if (!strcmp(name, "Voltage"))
        return g_variant_new_double(B.voltage);
    if (!strcmp(name, "TimeToEmpty"))
        return g_variant_new_int64(B.time_to_empty);
    if (!strcmp(name, "TimeToFull"))
        return g_variant_new_int64(B.time_to_full);
    if (!strcmp(name, "Percentage"))
        return g_variant_new_double(B.percentage);
    if (!strcmp(name, "Temperature"))
        return g_variant_new_double(B.temperature);
    if (!strcmp(name, "State"))
        return g_variant_new_uint32(B.state);
    if (!strcmp(name, "Capacity"))
        return g_variant_new_double(100.0);
    if (!strcmp(name, "Technology"))
        return g_variant_new_uint32(B.technology);
    if (!strcmp(name, "WarningLevel"))
        return g_variant_new_uint32(warning_level());
    if (!strcmp(name, "BatteryLevel"))
        return g_variant_new_uint32(1); // none: use Percentage
    if (!strcmp(name, "IconName"))
        return g_variant_new_string(icon_name());
    if (!strcmp(name, "CapacityLevel"))
        return g_variant_new_string("");
    if (!strcmp(name, "ChargeEndThreshold"))
        return g_variant_new_uint32(100);
zero:;
    // Anything else (thresholds, cycles, luminosity...): neutral value of the declared type.
    GDBusPropertyInfo *info = g_dbus_interface_info_lookup_property(device_info->interfaces[0], name);
    if (!info)
        return NULL;
    switch (info->signature[0]) {
    case 'b': return g_variant_new_boolean(FALSE);
    case 'd': return g_variant_new_double(0);
    case 'i': return g_variant_new_int32(!strcmp(name, "ChargeCycles") ? -1 : 0);
    case 'u': return g_variant_new_uint32(0);
    case 't': return g_variant_new_uint64(0);
    case 'x': return g_variant_new_int64(0);
    case 's': return g_variant_new_string(ac && !strcmp(name, "IconName") ? "ac-adapter-symbolic" : "");
    }
    return NULL;
}

static GVariant *manager_property(const char *name)
{
    if (!strcmp(name, "DaemonVersion"))
        return g_variant_new_string("1.91.5");
    if (!strcmp(name, "OnBattery"))
        return g_variant_new_boolean(B.valid && !B.plugged);
    if (!strcmp(name, "LidIsClosed") || !strcmp(name, "LidIsPresent"))
        return g_variant_new_boolean(FALSE);
    return NULL;
}

static GVariant *get_property(GDBusConnection *c, const gchar *sender, const gchar *path, const gchar *iface,
                              const gchar *name, GError **error, gpointer data)
{
    GVariant *v = strcmp(path, UPOWER_PATH) ? device_property(path, name) : manager_property(name);
    if (!v)
        g_set_error(error, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_PROPERTY, "No property %s", name);
    return v;
}

// ---------------------------------------------------------------- methods

static void manager_call(GDBusConnection *c, const gchar *sender, const gchar *path, const gchar *iface,
                         const gchar *method, GVariant *params, GDBusMethodInvocation *inv, gpointer data)
{
    if (!strcmp(method, "EnumerateDevices")) {
        GVariantBuilder b;
        g_variant_builder_init(&b, G_VARIANT_TYPE("ao"));
        g_variant_builder_add(&b, "o", AC_PATH);
        g_variant_builder_add(&b, "o", BATTERY_PATH);
        g_dbus_method_invocation_return_value(inv, g_variant_new("(ao)", &b));
    } else if (!strcmp(method, "EnumerateKbdBacklights")) {
        g_dbus_method_invocation_return_value(inv, g_variant_new("(ao)", NULL));
    } else if (!strcmp(method, "GetDisplayDevice")) {
        g_dbus_method_invocation_return_value(inv, g_variant_new("(o)", DISPLAY_PATH));
    } else if (!strcmp(method, "GetCriticalAction")) {
        g_dbus_method_invocation_return_value(inv, g_variant_new("(s)", "PowerOff"));
    } else {
        g_dbus_method_invocation_return_error(inv, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_METHOD, "Unknown method %s", method);
    }
}

static void device_call(GDBusConnection *c, const gchar *sender, const gchar *path, const gchar *iface,
                        const gchar *method, GVariant *params, GDBusMethodInvocation *inv, gpointer data)
{
    if (!strcmp(method, "Refresh"))
        g_dbus_method_invocation_return_value(inv, NULL);
    else if (!strcmp(method, "GetHistory"))
        g_dbus_method_invocation_return_value(inv, g_variant_new("(a(udu))", NULL));
    else if (!strcmp(method, "GetStatistics"))
        g_dbus_method_invocation_return_value(inv, g_variant_new("(a(dd))", NULL));
    else
        g_dbus_method_invocation_return_error(inv, G_DBUS_ERROR, G_DBUS_ERROR_NOT_SUPPORTED, "%s is not supported", method);
}

static const GDBusInterfaceVTable manager_vtable = {manager_call, get_property, NULL};
static const GDBusInterfaceVTable device_vtable = {device_call, get_property, NULL};

// ---------------------------------------------------------------- updates

static void emit_all_changed(const char *path, GDBusInterfaceInfo *iface)
{
    GVariantBuilder changed;
    g_variant_builder_init(&changed, G_VARIANT_TYPE("a{sv}"));
    for (GDBusPropertyInfo **p = iface->properties; p && *p; p++) {
        GVariant *v = !strcmp(path, UPOWER_PATH) ? manager_property((*p)->name) : device_property(path, (*p)->name);
        if (v)
            g_variant_builder_add(&changed, "{sv}", (*p)->name, v);
    }
    g_dbus_connection_emit_signal(bus, NULL, path, "org.freedesktop.DBus.Properties", "PropertiesChanged",
                                  g_variant_new("(sa{sv}as)", iface->name, &changed, NULL), NULL);
}

static gboolean poll_file(gpointer data)
{
    struct stat st;
    if (stat(battery_file, &st) != 0 || (st.st_mtime == file_mtime && st.st_ino == file_ino))
        return G_SOURCE_CONTINUE;
    gchar *text = NULL;
    if (!g_file_get_contents(battery_file, &text, NULL, NULL))
        return G_SOURCE_CONTINUE;
    file_mtime = st.st_mtime;
    file_ino = st.st_ino;
    struct battery next;
    parse(text, &next);
    g_free(text);
    struct battery old = B;
    B = next;
    old.update_time = B.update_time;
    if (!bus || !memcmp(&old, &B, sizeof(B)))
        return G_SOURCE_CONTINUE;
    emit_all_changed(BATTERY_PATH, device_info->interfaces[0]);
    emit_all_changed(DISPLAY_PATH, device_info->interfaces[0]);
    emit_all_changed(AC_PATH, device_info->interfaces[0]);
    emit_all_changed(UPOWER_PATH, upower_info->interfaces[0]);
    return G_SOURCE_CONTINUE;
}

static GDBusNodeInfo *load_interface(const char *file)
{
    gchar *xml = NULL;
    GError *error = NULL;
    if (!g_file_get_contents(file, &xml, NULL, &error)) {
        g_printerr("archdroid-upower: %s\n", error->message);
        exit(1);
    }
    // upower's files use DTD entities (&ERROR_GENERAL;) in their docs: GMarkup knows
    // only the XML ones.
    GRegex *entity = g_regex_new("&(?!(amp|lt|gt|quot|apos|#[0-9]+|#x[0-9a-fA-F]+);)[A-Za-z_][A-Za-z0-9_]*;", 0, 0, NULL);
    gchar *clean = g_regex_replace_literal(entity, xml, -1, 0, "", 0, NULL);
    g_regex_unref(entity);
    g_free(xml);
    GDBusNodeInfo *info = clean ? g_dbus_node_info_new_for_xml(clean, &error) : NULL;
    g_free(clean);
    if (!info || !info->interfaces || !info->interfaces[0]) {
        g_printerr("archdroid-upower: bad %s: %s\n", file, error ? error->message : "no interface");
        exit(1);
    }
    return info;
}

static void on_bus(GDBusConnection *connection, const gchar *name, gpointer data)
{
    bus = connection;
    GError *error = NULL;
    if (!g_dbus_connection_register_object(bus, UPOWER_PATH, upower_info->interfaces[0], &manager_vtable, NULL, NULL, &error)
        || !g_dbus_connection_register_object(bus, BATTERY_PATH, device_info->interfaces[0], &device_vtable, NULL, NULL, &error)
        || !g_dbus_connection_register_object(bus, AC_PATH, device_info->interfaces[0], &device_vtable, NULL, NULL, &error)
        || !g_dbus_connection_register_object(bus, DISPLAY_PATH, device_info->interfaces[0], &device_vtable, NULL, NULL, &error)) {
        g_printerr("archdroid-upower: %s\n", error->message);
        exit(1);
    }
}

static void on_name(GDBusConnection *connection, const gchar *name, gpointer data)
{
    g_print("archdroid-upower: %s owned, battery %s %.0f%%\n", name, B.valid ? "known" : "unknown", B.percentage);
}

static void on_lost(GDBusConnection *connection, const gchar *name, gpointer data)
{
    g_printerr("archdroid-upower: cannot own %s on the system bus\n", name);
    exit(1);
}

int main(void)
{
    battery_file = g_getenv("ARCHDROID_BATTERY_FILE");
    if (!battery_file || !*battery_file)
        battery_file = "/tmp/archdroid-battery";
    upower_info = load_interface(IFACE_DIR "org.freedesktop.UPower.xml");
    device_info = load_interface(IFACE_DIR "org.freedesktop.UPower.Device.xml");
    poll_file(NULL);
    g_bus_own_name(G_BUS_TYPE_SYSTEM, "org.freedesktop.UPower", G_BUS_NAME_OWNER_FLAGS_NONE, on_bus, on_name, on_lost,
                   NULL, NULL);
    g_timeout_add_seconds(POLL_SECONDS, poll_file, NULL);
    g_main_loop_run(g_main_loop_new(NULL, FALSE));
    return 0;
}
