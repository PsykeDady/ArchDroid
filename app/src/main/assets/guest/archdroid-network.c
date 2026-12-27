// ArchDroid: minimal, read-only org.freedesktop.NetworkManager for the guest (Plasma's network
// icon, its system monitor, programs asking whether there is a connection), fed by the Android app.
//
// The real NetworkManager needs root and Android manages the network. The app (NetStat.java)
// writes the default network as key=value lines to ARCHDROID_NETWORK_FILE and live byte counters
// to the /proc/net/dev it binds in the guest. This service exports, on the private system bus, one
// device with its active connection, or none while offline:
//   /org/freedesktop/NetworkManager{,/Settings,/AgentManager}             always
//   .../Devices/N  .../ActiveConnection/N  .../Settings/N  .../IP{4,6}Config/N  .../AccessPoint/N
// N grows whenever the network changes, as clients never expect a path to change its nature.
// Interfaces come from networkmanager's own introspection XML, so signatures match the real one;
// properties not listed below answer the neutral value of their type. Changes are refused.
// Build: see build-native.sh.
#include <arpa/inet.h>
#include <gio/gio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NM "org.freedesktop.NetworkManager"
#define ROOT "/org/freedesktop/NetworkManager"
#define POLL_SECONDS 2

enum { DEV_ETHERNET = 1, DEV_WIFI = 2, DEV_MODEM = 8, DEV_GENERIC = 14 };
enum { NM_DISCONNECTED = 20, NM_CONNECTED_SITE = 60, NM_CONNECTED_GLOBAL = 70 };
enum { CONNECTIVITY_NONE = 1, CONNECTIVITY_PORTAL = 2, CONNECTIVITY_LIMITED = 3, CONNECTIVITY_FULL = 4 };
#define DEVICE_ACTIVATED 100
#define ACTIVE_ACTIVATED 2

static GDBusConnection *bus;
static const char *state_file;
static GHashTable *state; // key -> value from the app
static gchar *state_text;
static guint serial;
static guint refresh_ms;
static guint stats_timer;

// ---------------------------------------------------------------- the app's file

static const char *get(const char *key)
{
    const char *value = state ? g_hash_table_lookup(state, key) : NULL;
    return value ? value : "";
}
static int number(const char *key) { return atoi(get(key)); }
static gboolean online(void) { return *get("type") && strcmp(get("type"), "none"); }

static guint32 device_type(void)
{
    const char *type = get("type");
    return !strcmp(type, "wifi") ? DEV_WIFI : !strcmp(type, "ethernet") ? DEV_ETHERNET
           : !strcmp(type, "cellular") ? DEV_MODEM : DEV_GENERIC;
}
static const char *connection_type(void)
{
    switch (device_type()) {
    case DEV_WIFI: return "802-11-wireless";
    case DEV_ETHERNET: return "802-3-ethernet";
    case DEV_MODEM: return "gsm";
    }
    return "generic";
}
static const char *connection_name(void)
{
    if (*get("name"))
        return get("name");
    switch (device_type()) {
    case DEV_WIFI: return "Wi-Fi";
    case DEV_ETHERNET: return "Ethernet";
    case DEV_MODEM: return "Android";
    }
    return "Android";
}
static guint32 connectivity(void)
{
    return !online() ? CONNECTIVITY_NONE : number("internet") ? CONNECTIVITY_FULL
           : number("portal") ? CONNECTIVITY_PORTAL : CONNECTIVITY_LIMITED;
}
static guint32 nm_state(void)
{
    return !online() ? NM_DISCONNECTED : number("internet") ? NM_CONNECTED_GLOBAL : NM_CONNECTED_SITE;
}
static guint32 metered(void) { return !online() ? 0 : number("metered") ? 1 : 2; }

static guint64 counter(gboolean received)
{
    gchar *text = NULL;
    guint64 result = 0;
    if (!g_file_get_contents("/proc/net/dev", &text, NULL, NULL))
        return 0;
    gchar **lines = g_strsplit(text, "\n", -1);
    for (gchar **l = lines; *l; l++) {
        char *colon = strchr(*l, ':');
        if (!colon)
            continue;
        *colon = 0;
        unsigned long long rx = 0, tx = 0;
        if (!strcmp(g_strstrip(*l), get("interface"))
            && sscanf(colon + 1, "%llu %*u %*u %*u %*u %*u %*u %*u %llu", &rx, &tx) == 2)
            result = received ? rx : tx;
    }
    g_strfreev(lines);
    g_free(text);
    return result;
}

// ---------------------------------------------------------------- values

static const char *path_of(const char *kind) // "Devices" -> ".../Devices/3"; "/" while offline
{
    static char slots[8][96];
    static int next;
    if (!online())
        return "/";
    char *out = slots[next++ % 8];
    snprintf(out, sizeof(slots[0]), ROOT "/%s/%u", kind, serial);
    return out;
}
static GVariant *path_value(const char *kind) { return g_variant_new_object_path(path_of(kind)); }
static GVariant *path_list(const char *kind)
{
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("ao"));
    if (online())
        g_variant_builder_add(&b, "o", path_of(kind));
    return g_variant_builder_end(&b);
}
static GVariant *bytes(const void *data, gsize size)
{
    return g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, data, size, 1);
}
static const char *uuid(void)
{
    static char text[64];
    snprintf(text, sizeof(text), "a6c4d201-0000-4000-8000-%012u", device_type()); // same network kind, same id
    return text;
}

// "address/prefix,..." of one family -> AddressData; "address,..." -> name servers
static gboolean is_v6(const char *address) { return strchr(address, ':') != NULL; }

static GVariant *address_data(gboolean v6)
{
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("aa{sv}"));
    gchar **list = g_strsplit(get("addresses"), ",", -1);
    for (gchar **a = list; *a; a++) {
        char *slash = strchr(*a, '/');
        if (!slash || is_v6(*a) != v6)
            continue;
        *slash = 0;
        g_variant_builder_open(&b, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&b, "{sv}", "address", g_variant_new_string(*a));
        g_variant_builder_add(&b, "{sv}", "prefix", g_variant_new_uint32(atoi(slash + 1)));
        g_variant_builder_close(&b);
    }
    g_strfreev(list);
    return g_variant_builder_end(&b);
}
static GVariant *legacy_addresses4(void)
{
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("aau"));
    gchar **list = g_strsplit(get("addresses"), ",", -1);
    guint32 gateway = 0;
    inet_pton(AF_INET, get("gateway4"), &gateway);
    for (gchar **a = list; *a; a++) {
        char *slash = strchr(*a, '/');
        guint32 address;
        if (!slash)
            continue;
        *slash = 0;
        if (inet_pton(AF_INET, *a, &address) == 1) {
            g_variant_builder_open(&b, G_VARIANT_TYPE("au"));
            g_variant_builder_add(&b, "u", address);
            g_variant_builder_add(&b, "u", (guint32)atoi(slash + 1));
            g_variant_builder_add(&b, "u", gateway);
            g_variant_builder_close(&b);
        }
    }
    g_strfreev(list);
    return g_variant_builder_end(&b);
}
static GVariant *name_servers(const char *signature)
{
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE(signature));
    gchar **list = g_strsplit(get("dns"), ",", -1);
    for (gchar **a = list; *a; a++) {
        guint8 raw[16];
        if (!strcmp(signature, "aay")) {
            if (inet_pton(AF_INET6, *a, raw) == 1)
                g_variant_builder_add_value(&b, bytes(raw, 16));
        } else if (inet_pton(AF_INET, *a, raw) == 1) {
            if (!strcmp(signature, "au")) {
                guint32 address;
                memcpy(&address, raw, 4);
                g_variant_builder_add(&b, "u", address);
            } else {
                g_variant_builder_open(&b, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&b, "{sv}", "address", g_variant_new_string(*a));
                g_variant_builder_close(&b);
            }
        }
    }
    g_strfreev(list);
    return g_variant_builder_end(&b);
}

static GVariant *settings_value(void)
{
    GVariantBuilder all;
    g_variant_builder_init(&all, G_VARIANT_TYPE("a{sa{sv}}"));
    g_variant_builder_open(&all, G_VARIANT_TYPE("{sa{sv}}"));
    g_variant_builder_add(&all, "s", "connection");
    g_variant_builder_open(&all, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&all, "{sv}", "id", g_variant_new_string(connection_name()));
    g_variant_builder_add(&all, "{sv}", "uuid", g_variant_new_string(uuid()));
    g_variant_builder_add(&all, "{sv}", "type", g_variant_new_string(connection_type()));
    g_variant_builder_add(&all, "{sv}", "interface-name", g_variant_new_string(get("interface")));
    g_variant_builder_add(&all, "{sv}", "read-only", g_variant_new_boolean(TRUE));
    g_variant_builder_close(&all);
    g_variant_builder_close(&all);
    g_variant_builder_open(&all, G_VARIANT_TYPE("{sa{sv}}"));
    g_variant_builder_add(&all, "s", connection_type());
    g_variant_builder_open(&all, G_VARIANT_TYPE("a{sv}"));
    if (device_type() == DEV_WIFI) {
        g_variant_builder_add(&all, "{sv}", "ssid", bytes(connection_name(), strlen(connection_name())));
        g_variant_builder_add(&all, "{sv}", "mode", g_variant_new_string("infrastructure"));
    }
    g_variant_builder_close(&all);
    g_variant_builder_close(&all);
    for (int i = 0; i < 2; i++) {
        g_variant_builder_open(&all, G_VARIANT_TYPE("{sa{sv}}"));
        g_variant_builder_add(&all, "s", i ? "ipv6" : "ipv4");
        g_variant_builder_open(&all, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&all, "{sv}", "method", g_variant_new_string("auto"));
        g_variant_builder_close(&all);
        g_variant_builder_close(&all);
    }
    return g_variant_builder_end(&all);
}

#define IS(x) (!strcmp(name, x))
#define STR(x) g_variant_new_string(x)
#define U32(x) g_variant_new_uint32(x)
#define BOOL(x) g_variant_new_boolean(x)

// iface without the "org.freedesktop.NetworkManager" prefix; NULL = neutral value
static GVariant *known_property(const char *iface, const char *name)
{
    if (!*iface) {
        if (IS("Devices") || IS("AllDevices")) return path_list("Devices");
        if (IS("ActiveConnections")) return path_list("ActiveConnection");
        if (IS("PrimaryConnection")) return path_value("ActiveConnection");
        if (IS("PrimaryConnectionType")) return STR(online() ? connection_type() : "");
        if (IS("NetworkingEnabled")) return BOOL(TRUE);
        // The radio's switch is Android's; "enabled" here keeps Plasma from saying Wi-Fi is off.
        if (IS("WirelessEnabled") || IS("WirelessHardwareEnabled")) return BOOL(TRUE);
        if (IS("WwanEnabled") || IS("WwanHardwareEnabled")) return BOOL(TRUE);
        if (IS("Metered")) return U32(metered());
        if (IS("RadioFlags")) return U32(1); // the Wi-Fi adapter exists
        if (IS("Version")) return STR("1.58.1");
        if (IS("State")) return U32(nm_state());
        if (IS("Connectivity")) return U32(connectivity());
        if (IS("ConnectivityCheckAvailable") || IS("ConnectivityCheckEnabled")) return BOOL(TRUE);
    } else if (!strcmp(iface, ".Device")) {
        if (IS("Udi") || IS("Path")) return STR(get("interface"));
        if (IS("Interface") || IS("IpInterface")) return STR(get("interface"));
        if (IS("Driver")) return STR("android");
        if (IS("Capabilities")) return U32(1); // NetworkManager supports it
        if (IS("State")) return U32(DEVICE_ACTIVATED);
        if (IS("StateReason")) return g_variant_new("(uu)", DEVICE_ACTIVATED, 0);
        if (IS("ActiveConnection")) return path_value("ActiveConnection");
        if (IS("Ip4Config")) return path_value("IP4Config");
        if (IS("Ip6Config")) return path_value("IP6Config");
        if (IS("Managed") || IS("Autoconnect") || IS("Real")) return BOOL(TRUE);
        if (IS("DeviceType")) return U32(device_type());
        if (IS("AvailableConnections")) return path_list("Settings");
        if (IS("Mtu")) return U32(number("mtu") > 0 ? number("mtu") : 1500);
        if (IS("Metered")) return U32(metered());
        if (IS("Ip4Connectivity") || IS("Ip6Connectivity")) return U32(connectivity());
        if (IS("InterfaceFlags")) return U32(0x10003); // up, lower up, carrier
    } else if (!strcmp(iface, ".Device.Wireless")) {
        if (IS("Mode")) return U32(2); // infrastructure
        if (IS("Bitrate")) return U32(number("bitrate"));
        if (IS("AccessPoints")) return path_list("AccessPoint");
        if (IS("ActiveAccessPoint")) return path_value("AccessPoint");
        if (IS("LastScan")) return g_variant_new_int64(-1);
    } else if (!strcmp(iface, ".Device.Wired")) {
        if (IS("Speed")) return U32(number("bitrate") / 1000);
        if (IS("Carrier")) return BOOL(TRUE);
    } else if (!strcmp(iface, ".Device.Statistics")) {
        if (IS("RefreshRateMs")) return U32(refresh_ms);
        if (IS("RxBytes")) return g_variant_new_uint64(counter(TRUE));
        if (IS("TxBytes")) return g_variant_new_uint64(counter(FALSE));
    } else if (!strcmp(iface, ".AccessPoint")) {
        if (IS("Ssid")) return bytes(connection_name(), strlen(connection_name()));
        if (IS("Mode")) return U32(2);
        if (IS("Frequency")) return U32(number("frequency"));
        if (IS("MaxBitrate")) return U32(number("bitrate"));
        if (IS("Strength")) return g_variant_new_byte(CLAMP(number("strength"), 0, 100));
        if (IS("LastSeen")) return g_variant_new_int32(1);
    } else if (!strcmp(iface, ".Connection.Active")) {
        if (IS("Connection")) return path_value("Settings");
        if (IS("SpecificObject")) return device_type() == DEV_WIFI ? path_value("AccessPoint") : NULL;
        if (IS("Id")) return STR(connection_name());
        if (IS("Uuid")) return STR(uuid());
        if (IS("Type")) return STR(connection_type());
        if (IS("Devices")) return path_list("Devices");
        if (IS("State")) return U32(ACTIVE_ACTIVATED);
        if (IS("StateFlags")) return U32(0x4 | 0x8 | 0x10); // layer 2, IPv4 and IPv6 ready
        if (IS("Default")) return BOOL(TRUE);
        if (IS("Default6")) return BOOL(*get("gateway6") != 0);
        if (IS("Ip4Config")) return path_value("IP4Config");
        if (IS("Ip6Config")) return path_value("IP6Config");
    } else if (!strcmp(iface, ".IP4Config")) {
        if (IS("Addresses")) return legacy_addresses4();
        if (IS("AddressData")) return address_data(FALSE);
        if (IS("Gateway")) return STR(get("gateway4"));
        if (IS("Nameservers")) return name_servers("au");
        if (IS("NameserverData")) return name_servers("aa{sv}");
    } else if (!strcmp(iface, ".IP6Config")) {
        if (IS("AddressData")) return address_data(TRUE);
        if (IS("Gateway")) return STR(get("gateway6"));
        if (IS("Nameservers")) return name_servers("aay");
    } else if (!strcmp(iface, ".Settings")) {
        if (IS("Connections")) return path_list("Settings");
        if (IS("Hostname")) return STR(g_get_host_name());
        if (IS("CanModify")) return BOOL(FALSE);
    }
    return NULL;
}

static GVariant *property_value(const char *iface, const GDBusPropertyInfo *info)
{
    GVariant *value = known_property(iface + strlen(NM), info->name);
    if (value)
        return value;
    switch (info->signature[0]) {
    case 'b': return g_variant_new_boolean(FALSE);
    case 'i': return g_variant_new_int32(0);
    case 'u': return g_variant_new_uint32(0);
    case 't': return g_variant_new_uint64(0);
    case 'x': return g_variant_new_int64(0);
    case 'y': return g_variant_new_byte(0);
    case 's': return g_variant_new_string("");
    case 'o': return g_variant_new_object_path("/");
    case 'a': return g_variant_new_array(G_VARIANT_TYPE(info->signature + 1), NULL, 0);
    }
    return NULL;
}

// ---------------------------------------------------------------- exported objects

struct object {
    gchar *path;
    GDBusInterfaceInfo *info;
    guint id;
    GHashTable *sent; // property name -> last announced value
};
static GPtrArray *objects;
static GHashTable *infos; // interface name -> GDBusInterfaceInfo, NULL = not in this networkmanager

static GVariant *all_properties(const GDBusInterfaceInfo *info)
{
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    for (GDBusPropertyInfo **p = info->properties; p && *p; p++) {
        GVariant *value = property_value(info->name, *p);
        if (value)
            g_variant_builder_add(&b, "{sv}", (*p)->name, value);
    }
    return g_variant_builder_end(&b);
}

static GVariant *get_property(GDBusConnection *c, const gchar *sender, const gchar *path, const gchar *iface,
                              const gchar *name, GError **error, gpointer data)
{
    const struct object *o = data;
    GDBusPropertyInfo *info = g_dbus_interface_info_lookup_property(o->info, name);
    GVariant *value = info ? property_value(iface, info) : NULL;
    if (!value)
        g_set_error(error, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_PROPERTY, "No property %s", name);
    return value;
}

static void announce(struct object *o);

static gboolean stats_tick(gpointer data)
{
    for (guint i = 0; i < objects->len; i++) {
        struct object *o = g_ptr_array_index(objects, i);
        if (g_str_has_suffix(o->info->name, ".Statistics"))
            announce(o);
    }
    return G_SOURCE_CONTINUE;
}

static gboolean set_property(GDBusConnection *c, const gchar *sender, const gchar *path, const gchar *iface,
                             const gchar *name, GVariant *value, GError **error, gpointer data)
{
    if (!strcmp(name, "RefreshRateMs")) {
        refresh_ms = g_variant_get_uint32(value);
        if (stats_timer)
            g_source_remove(stats_timer);
        // The app refreshes the counters once a second.
        stats_timer = refresh_ms ? g_timeout_add(MAX(refresh_ms, 1000), stats_tick, NULL) : 0;
        stats_tick(NULL);
        return TRUE;
    }
    g_set_error(error, G_DBUS_ERROR, G_DBUS_ERROR_ACCESS_DENIED, "The network is managed by Android");
    return FALSE;
}

static void method_call(GDBusConnection *c, const gchar *sender, const gchar *path, const gchar *iface,
                        const gchar *method, GVariant *params, GDBusMethodInvocation *inv, gpointer data)
{
    GVariant *result = NULL;
#define M(x) (!strcmp(method, x))
    if (M("GetDevices") || M("GetAllDevices"))
        result = g_variant_new("(@ao)", path_list("Devices"));
    else if (M("GetAccessPoints") || M("GetAllAccessPoints"))
        result = g_variant_new("(@ao)", path_list("AccessPoint"));
    else if (M("ListConnections"))
        result = g_variant_new("(@ao)", path_list("Settings"));
    else if (M("GetDeviceByIpIface") && online()) {
        const char *wanted;
        g_variant_get(params, "(&s)", &wanted);
        if (!strcmp(wanted, get("interface")))
            result = g_variant_new("(o)", path_of("Devices"));
    } else if (M("GetConnectionByUuid") && online()) {
        const char *wanted;
        g_variant_get(params, "(&s)", &wanted);
        if (!strcmp(wanted, uuid()))
            result = g_variant_new("(o)", path_of("Settings"));
    } else if (M("state"))
        result = g_variant_new("(u)", nm_state());
    else if (M("CheckConnectivity"))
        result = g_variant_new("(u)", connectivity());
    else if (M("GetLogging"))
        result = g_variant_new("(ss)", "INFO", "");
    else if (M("GetPermissions")) {
        static const char *denied[] = {"enable-disable-network", "enable-disable-wifi", "enable-disable-wwan", "sleep-wake",
                                       "network-control", "wifi.share.protected", "wifi.share.open", "wifi.scan",
                                       "settings.modify.system", "settings.modify.own", "settings.modify.hostname"};
        GVariantBuilder b;
        g_variant_builder_init(&b, G_VARIANT_TYPE("a{ss}"));
        for (gsize i = 0; i < G_N_ELEMENTS(denied); i++) {
            gchar *permission = g_strconcat(NM ".", denied[i], NULL);
            g_variant_builder_add(&b, "{ss}", permission, "no");
            g_free(permission);
        }
        result = g_variant_new("(a{ss})", &b);
    } else if (M("GetSettings"))
        result = g_variant_new("(@a{sa{sv}})", settings_value());
    else if (M("GetSecrets"))
        result = g_variant_new("(a{sa{sv}})", NULL);
    else if (M("GetAppliedConnection"))
        result = g_variant_new("(@a{sa{sv}}t)", settings_value(), (guint64)1);
    else if (M("Register") || M("RegisterWithCapabilities") || M("Unregister") || M("RequestScan"))
        result = g_variant_new("()"); // nothing to do: no secrets are ever asked, Android scans
#undef M
    if (result)
        g_dbus_method_invocation_return_value(inv, result);
    else
        g_dbus_method_invocation_return_dbus_error(inv, NM ".PermissionDenied", "The network is managed by Android");
}

static const GDBusInterfaceVTable vtable = {method_call, get_property, set_property};

static GDBusInterfaceInfo *interface_info(const char *suffix)
{
    gchar *name = g_strconcat(NM, suffix, NULL);
    gpointer found = NULL;
    if (g_hash_table_lookup_extended(infos, name, NULL, &found)) {
        g_free(name);
        return found;
    }
    gchar *file = g_strdup_printf("/usr/share/dbus-1/interfaces/%s.xml", name), *xml = NULL;
    GError *error = NULL;
    if (g_file_get_contents(file, &xml, NULL, &error)) {
        // DTD entities in the docs: GMarkup knows only the XML ones.
        GRegex *entity = g_regex_new("&(?!(amp|lt|gt|quot|apos|#[0-9]+|#x[0-9a-fA-F]+);)[A-Za-z_][A-Za-z0-9_]*;", 0, 0, NULL);
        gchar *clean = g_regex_replace_literal(entity, xml, -1, 0, "", 0, NULL);
        GDBusNodeInfo *node = clean ? g_dbus_node_info_new_for_xml(clean, &error) : NULL;
        if (node)
            found = g_dbus_node_info_lookup_interface(node, name); // node is kept for good
        g_regex_unref(entity);
        g_free(clean);
        g_free(xml);
    }
    if (!found)
        g_printerr("archdroid-network: no %s: %s\n", name, error ? error->message : "not in the file");
    g_clear_error(&error);
    g_free(file);
    g_hash_table_insert(infos, name, found);
    return found;
}

static void export(const char *path, const char *suffix)
{
    GDBusInterfaceInfo *info = interface_info(suffix);
    if (!info)
        return;
    struct object *o = g_new0(struct object, 1);
    GError *error = NULL;
    o->path = g_strdup(path);
    o->info = info;
    o->sent = g_hash_table_new_full(g_str_hash, g_str_equal, NULL, (GDestroyNotify)g_variant_unref);
    for (GDBusPropertyInfo **p = info->properties; p && *p; p++) {
        GVariant *value = property_value(info->name, *p);
        if (value)
            g_hash_table_insert(o->sent, (*p)->name, g_variant_ref_sink(value));
    }
    o->id = g_dbus_connection_register_object(bus, path, info, &vtable, o, NULL, &error);
    if (!o->id)
        g_printerr("archdroid-network: %s %s: %s\n", path, info->name, error->message);
    g_clear_error(&error);
    g_ptr_array_add(objects, o);
}

static void emit(const char *path, const char *iface, const char *signal, GVariant *params)
{
    g_dbus_connection_emit_signal(bus, NULL, path, iface, signal, params, NULL);
}

// PropertiesChanged with what differs from the last announcement.
static void announce(struct object *o)
{
    GVariantBuilder changed;
    gboolean any = FALSE;
    g_variant_builder_init(&changed, G_VARIANT_TYPE("a{sv}"));
    for (GDBusPropertyInfo **p = o->info->properties; p && *p; p++) {
        GVariant *value = property_value(o->info->name, *p);
        if (!value)
            continue;
        g_variant_ref_sink(value);
        GVariant *before = g_hash_table_lookup(o->sent, (*p)->name);
        if (before && g_variant_equal(before, value)) {
            g_variant_unref(value);
            continue;
        }
        g_variant_builder_add(&changed, "{sv}", (*p)->name, value);
        g_hash_table_insert(o->sent, (*p)->name, value);
        any = TRUE;
    }
    if (any)
        emit(o->path, "org.freedesktop.DBus.Properties", "PropertiesChanged",
             g_variant_new("(sa{sv}as)", o->info->name, &changed, NULL));
    else
        g_variant_builder_clear(&changed);
}

// ---------------------------------------------------------------- ObjectManager (libnm: nmcli, GTK programs)

static const char manager_xml[] =
    "<node><interface name='org.freedesktop.DBus.ObjectManager'>"
    "<method name='GetManagedObjects'><arg type='a{oa{sa{sv}}}' name='objects' direction='out'/></method>"
    "<signal name='InterfacesAdded'><arg type='o' name='path'/><arg type='a{sa{sv}}' name='interfaces'/></signal>"
    "<signal name='InterfacesRemoved'><arg type='o' name='path'/><arg type='as' name='interfaces'/></signal>"
    "</interface></node>";

static GVariant *interfaces_of(const char *path)
{
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sa{sv}}"));
    for (guint i = 0; i < objects->len; i++) {
        struct object *o = g_ptr_array_index(objects, i);
        if (!strcmp(o->path, path))
            g_variant_builder_add(&b, "{s@a{sv}}", o->info->name, all_properties(o->info));
    }
    return g_variant_builder_end(&b);
}

static gboolean first_with_path(guint index)
{
    struct object *o = g_ptr_array_index(objects, index);
    for (guint i = 0; i < index; i++)
        if (!strcmp(((struct object *)g_ptr_array_index(objects, i))->path, o->path))
            return FALSE;
    return TRUE;
}

static void manager_call(GDBusConnection *c, const gchar *sender, const gchar *path, const gchar *iface,
                         const gchar *method, GVariant *params, GDBusMethodInvocation *inv, gpointer data)
{
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{oa{sa{sv}}}"));
    for (guint i = 0; i < objects->len; i++) {
        struct object *o = g_ptr_array_index(objects, i);
        if (first_with_path(i))
            g_variant_builder_add(&b, "{o@a{sa{sv}}}", o->path, interfaces_of(o->path));
    }
    g_dbus_method_invocation_return_value(inv, g_variant_new("(a{oa{sa{sv}}})", &b));
}
static const GDBusInterfaceVTable manager_vtable = {manager_call, NULL, NULL};

// ---------------------------------------------------------------- connecting and disconnecting

static guint fixed_objects; // the first ones, never removed

static void announce_fixed(void)
{
    for (guint i = 0; i < fixed_objects; i++)
        announce(g_ptr_array_index(objects, i));
}

static void connect_network(void)
{
    serial++;
    guint from = objects->len;
    const char *device = path_of("Devices");
    export(device, ".Device");
    export(device, ".Device.Statistics");
    export(device, device_type() == DEV_WIFI ? ".Device.Wireless" : device_type() == DEV_ETHERNET ? ".Device.Wired"
                   : device_type() == DEV_MODEM ? ".Device.Modem" : ".Device.Generic");
    if (device_type() == DEV_WIFI)
        export(path_of("AccessPoint"), ".AccessPoint");
    export(path_of("IP4Config"), ".IP4Config");
    export(path_of("IP6Config"), ".IP6Config");
    export(path_of("Settings"), ".Settings.Connection");
    export(path_of("ActiveConnection"), ".Connection.Active");
    for (guint i = from; i < objects->len; i++) {
        struct object *o = g_ptr_array_index(objects, i);
        if (first_with_path(i))
            emit("/org/freedesktop", "org.freedesktop.DBus.ObjectManager", "InterfacesAdded",
                 g_variant_new("(o@a{sa{sv}})", o->path, interfaces_of(o->path)));
    }
    emit(ROOT "/Settings", NM ".Settings", "NewConnection", g_variant_new("(o)", path_of("Settings")));
    emit(ROOT, NM, "DeviceAdded", g_variant_new("(o)", path_of("Devices")));
    announce_fixed();
    emit(ROOT, NM, "StateChanged", g_variant_new("(u)", nm_state()));
}

// Call while the old state is still in place: the paths come from it.
static void disconnect_network(GHashTable *next)
{
    gchar *device = g_strdup(path_of("Devices")), *settings = g_strdup(path_of("Settings"));
    emit(device, NM ".Device", "StateChanged", g_variant_new("(uuu)", 30, DEVICE_ACTIVATED, 0));
    emit(path_of("ActiveConnection"), NM ".Connection.Active", "StateChanged", g_variant_new("(uu)", 4, 0));
    GHashTable *old = state;
    state = next; // the manager must stop listing the objects before they go
    GHashTable *offline = NULL;
    if (online()) // straight from one network to another: announce the gap
        state = offline = g_hash_table_new(g_str_hash, g_str_equal);
    announce_fixed();
    emit(settings, NM ".Settings.Connection", "Removed", NULL);
    emit(ROOT "/Settings", NM ".Settings", "ConnectionRemoved", g_variant_new("(o)", settings));
    emit(ROOT, NM, "DeviceRemoved", g_variant_new("(o)", device));
    emit(ROOT, NM, "StateChanged", g_variant_new("(u)", nm_state()));
    while (objects->len > fixed_objects) {
        struct object *o = g_ptr_array_index(objects, objects->len - 1);
        const char *names[] = {o->info->name, NULL};
        emit("/org/freedesktop", "org.freedesktop.DBus.ObjectManager", "InterfacesRemoved", g_variant_new("(o^as)", o->path, names));
        if (o->id)
            g_dbus_connection_unregister_object(bus, o->id);
        g_ptr_array_remove_index(objects, objects->len - 1);
        g_hash_table_unref(o->sent);
        g_free(o->path);
        g_free(o);
    }
    if (offline)
        g_hash_table_unref(offline);
    state = old;
    g_free(device);
    g_free(settings);
}

static GHashTable *parse(const char *text)
{
    GHashTable *table = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    gchar **lines = g_strsplit(text, "\n", -1);
    for (gchar **l = lines; *l; l++) {
        char *eq = strchr(*l, '=');
        if (!eq)
            continue;
        *eq = 0;
        if (g_utf8_validate(eq + 1, -1, NULL)) // D-Bus strings must be UTF-8
            g_hash_table_insert(table, g_strdup(*l), g_strdup(eq + 1));
    }
    g_strfreev(lines);
    return table;
}

static gboolean poll_file(gpointer data)
{
    gchar *text = NULL;
    if (!g_file_get_contents(state_file, &text, NULL, NULL))
        return G_SOURCE_CONTINUE;
    if (!g_strcmp0(text, state_text)) {
        g_free(text);
        return G_SOURCE_CONTINUE;
    }
    g_free(state_text);
    state_text = text;
    GHashTable *next = parse(text), *old = state;
    if (!bus) {
        state = next;
        if (old)
            g_hash_table_unref(old);
        return G_SOURCE_CONTINUE;
    }
    gboolean was = online();
    gchar *before = g_strdup_printf("%s %s %s", get("type"), get("interface"), get("name"));
    state = next;
    gboolean is = online();
    gchar *after = g_strdup_printf("%s %s %s", get("type"), get("interface"), get("name"));
    gboolean same = was && is && !strcmp(before, after);
    state = old;
    if (was && !same)
        disconnect_network(next);
    state = next;
    if (is && !same)
        connect_network();
    if (same) {
        guint32 state_before = 0;
        GVariant *sent = g_hash_table_lookup(((struct object *)g_ptr_array_index(objects, 0))->sent, "State");
        if (sent)
            state_before = g_variant_get_uint32(sent);
        for (guint i = 0; i < objects->len; i++)
            announce(g_ptr_array_index(objects, i));
        if (state_before != nm_state())
            emit(ROOT, NM, "StateChanged", g_variant_new("(u)", nm_state()));
    }
    if (!same)
        g_print("archdroid-network: %s\n", is ? get("type") : "offline");
    if (old)
        g_hash_table_unref(old);
    g_free(before);
    g_free(after);
    return G_SOURCE_CONTINUE;
}

static void on_bus(GDBusConnection *connection, const gchar *name, gpointer data)
{
    bus = connection;
    export(ROOT, "");
    if (!objects->len)
        exit(1); // networkmanager not installed: nothing to imitate
    export(ROOT "/Settings", ".Settings");
    export(ROOT "/AgentManager", ".AgentManager");
    fixed_objects = objects->len;
    GDBusNodeInfo *manager = g_dbus_node_info_new_for_xml(manager_xml, NULL);
    g_dbus_connection_register_object(bus, "/org/freedesktop", manager->interfaces[0], &manager_vtable, NULL, NULL, NULL);
    if (online())
        connect_network();
}
static void on_name(GDBusConnection *connection, const gchar *name, gpointer data)
{
    g_print("archdroid-network: %s owned, %s\n", name, online() ? get("type") : "offline");
}
static void on_lost(GDBusConnection *connection, const gchar *name, gpointer data)
{
    g_printerr("archdroid-network: cannot own %s on the system bus\n", name);
    exit(1);
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    state_file = g_getenv("ARCHDROID_NETWORK_FILE");
    if (!state_file || !*state_file)
        state_file = "/tmp/archdroid-network";
    objects = g_ptr_array_new();
    infos = g_hash_table_new(g_str_hash, g_str_equal);
    poll_file(NULL);
    g_bus_own_name(G_BUS_TYPE_SYSTEM, NM, G_BUS_NAME_OWNER_FLAGS_NONE, on_bus, on_name, on_lost, NULL, NULL);
    g_timeout_add_seconds(POLL_SECONDS, poll_file, NULL);
    g_main_loop_run(g_main_loop_new(NULL, FALSE));
    return 0;
}
