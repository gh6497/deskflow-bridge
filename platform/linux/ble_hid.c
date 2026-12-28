/* Linux BlueZ GATT application for a Report Protocol-only BLE HID device.
 * The object model follows BlueZ 5.72 GattManager/LEAdvertisement APIs.
 * SPDX-License-Identifier: Apache-2.0 */
#include "ble_hid.h"
#include "ble_reports.h"

#ifdef __linux__
#include <gio/gio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/ioctl.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#define BLUEZ "org.bluez"
#define ROOT "/org/deskflow/otg"
#define HID_UUID "00001812-0000-1000-8000-00805f9b34fb"
#define CHAR_UUID "00002a4d-0000-1000-8000-00805f9b34fb"
#define MAP_UUID "00002a4b-0000-1000-8000-00805f9b34fb"
#define INFO_UUID "00002a4a-0000-1000-8000-00805f9b34fb"
#define REF_UUID "00002908-0000-1000-8000-00805f9b34fb"
#define BLE_POINTER_INTERVAL_NS UINT64_C(15000000)
/* Active BLE sessions pump pending motion on a 1 ms poll timeout. */
#define BLE_POINTER_POLL_NS UINT64_C(1000000)
#define BLE_ADV_REARM_DELAY_NS UINT64_C(250000000)
#define BLE_ADV_RETRY_DELAY_NS UINT64_C(500000000)
#define BLE_ADV_TIMEOUT_MS 2000
#define BLE_ADV_ATTEMPTS 3
#define BLE_ADV_MANAGER "org.bluez.LEAdvertisingManager1"
#define BLE_ADV_PATH ROOT "/advertisement"

/* Linux HCIGETCONNLIST ABI, also used by hcitool con. This socket is unbound
 * and only used for the read-only ioctl. No libbluetooth dependency. */
struct hci_connection {
    uint16_t handle;
    uint8_t address[6], type, outgoing;
    uint16_t state;
    uint32_t mode;
};
struct hci_connections {
    uint16_t adapter, count;
    struct hci_connection entries[64];
};
_Static_assert(sizeof(struct hci_connection) == 16, "Linux HCI connection ABI");
#define HCI_GET_CONNECTIONS _IOR('H', 212, int)
#define HCI_ACL_LINK 0x01
#define HCI_LE_LINK 0x80
#define HCI_LINK_CENTRAL 0x0001
#define HCI_LINK_CONNECTED 0x01

struct link_snapshot {
    unsigned le_count;
    bool classic, peripheral;
    char address[18];
    struct le_link { char address[18]; uint16_t handle; bool peripheral; } entries[64];
};

struct otg_ble_hid;
enum ble_kind { BLE_ROOT, BLE_SERVICE, BLE_REPORT, BLE_MAP, BLE_INFO,
                BLE_REF, BLE_ADV, BLE_LEDS, BLE_CONTROL };
#define BLE_OBJECT_COUNT 16
/* The keyboard output report uses a separate Report Reference. */
#define BLE_LED_REF BLE_INPUT_COUNT
struct ble_object { struct otg_ble_hid *b; enum ble_kind kind; int report; };

struct pending_call {
    bool done;
    GVariant *result;
    GError *error;
};

enum adv_operation { ADV_NONE, ADV_REMOVE, ADV_REGISTER };

struct otg_ble_hid {
    char *directed_owner;
    struct otg_ble_route *routes[OTG_BLE_MAX_PHONES];
    bool discover_routes;
    bool legacy_handles;
    GDBusConnection *bus;
    GDBusObjectManager *devices;
    char *peer_path;
    char *subscription_path[BLE_INPUT_COUNT];
    bool verified_subscription[BLE_INPUT_COUNT], foreign_subscription[BLE_INPUT_COUNT], classic_connected;
    char peer_address[18];
    const char *peer_wait_reason, *wait_reason;
    bool peer_connected, channel_ready;
    char *adapter;
    char *adapter_path;
    char *original_alias;
    guint registrations[BLE_OBJECT_COUNT];
    bool app_registered, adv_registered;
    struct pending_call adv_call;
    enum adv_operation adv_operation;
    unsigned adv_attempts, adv_peripherals;
    uint16_t adv_handles[64];
    bool adv_rearm;
    uint64_t adv_next_ns;
    bool resident, session_enabled;
    bool notifying[BLE_INPUT_COUNT], suspended;
    uint8_t values[BLE_INPUT_COUNT][OTG_REPORT_MAX_SIZE];
    int pending_input;
    uint64_t pointer_slot_ns;
    bool pointer_pending;
    int latency_fd;
    uint64_t last_ready_note_ns;
    int hci_fd;
    bool has_hci_event_fd;
    int hci_event_fd;
    bool has_peer_handle;
    uint16_t peer_handle;
    uint16_t hci_index;
    uint64_t link_interval_ns[4096];
    uint16_t link_latency[4096];
    bool (*read_links)(struct otg_ble_hid *, struct link_snapshot *);
    uint64_t pointer_interval_ns;
    uint8_t *report_map;
    size_t report_map_size;
    uint8_t *pending_desc[BLE_INPUT_COUNT];
    uint16_t pending_size[BLE_INPUT_COUNT];
    uint8_t leds;
    struct ble_object objects[BLE_OBJECT_COUNT];
};

static const gchar *xml =
"<node>"
"<interface name='org.freedesktop.DBus.ObjectManager'><method name='GetManagedObjects'><arg type='a{oa{sa{sv}}}' direction='out'/></method></interface>"
"<interface name='org.freedesktop.DBus.Properties'><method name='GetAll'><arg type='s' direction='in'/><arg type='a{sv}' direction='out'/></method><signal name='PropertiesChanged'><arg type='s'/><arg type='a{sv}'/><arg type='as'/></signal></interface>"
"<interface name='org.bluez.GattService1'><property name='UUID' type='s' access='read'/><property name='Primary' type='b' access='read'/><property name='Handle' type='q' access='read'/></interface>"
"<interface name='org.bluez.GattCharacteristic1'><method name='ReadValue'><arg type='a{sv}' direction='in'/><arg type='ay' direction='out'/></method><method name='StartNotify'/><method name='StopNotify'/><method name='AcquireNotify'><arg type='a{sv}' direction='in'/><arg type='h' direction='out'/><arg type='q' direction='out'/></method><method name='WriteValue'><arg type='ay' direction='in'/><arg type='a{sv}' direction='in'/></method><property name='UUID' type='s' access='read'/><property name='Service' type='o' access='read'/><property name='Flags' type='as' access='read'/><property name='Notifying' type='b' access='read'/><property name='NotifyAcquired' type='b' access='read'/><property name='Handle' type='q' access='read'/></interface>"
"<interface name='org.bluez.GattDescriptor1'><method name='ReadValue'><arg type='a{sv}' direction='in'/><arg type='ay' direction='out'/></method><property name='UUID' type='s' access='read'/><property name='Characteristic' type='o' access='read'/><property name='Flags' type='as' access='read'/><property name='Handle' type='q' access='read'/></interface>"
"<interface name='org.bluez.LEAdvertisement1'><method name='Release'/><property name='Type' type='s' access='read'/><property name='ServiceUUIDs' type='as' access='read'/><property name='LocalName' type='s' access='read'/><property name='Appearance' type='q' access='read'/></interface>"
"</node>";

static GDBusNodeInfo *node_info;

static void call_finished(GObject *source, GAsyncResult *result, gpointer user)
{
    struct pending_call *call = user;
    call->result = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source),
                                                 result, &call->error);
    call->done = true;
}

/* BlueZ calls back into the exported ObjectManager while registering an
 * application.  A synchronous D-Bus call here deadlocks the GLib dispatch
 * context, so keep dispatching until the asynchronous request completes. */
static GVariant *call_wait(struct otg_ble_hid *b, const char *interface,
                            const char *method, GVariant *parameters,
                            GError **error)
{
    struct pending_call call = {0};
    g_dbus_connection_call(b->bus, BLUEZ, b->adapter_path, interface, method,
                            parameters, NULL, G_DBUS_CALL_FLAGS_NONE, -1, NULL,
                            call_finished, &call);
    while (!call.done) {
        g_main_context_iteration(NULL, TRUE);
    }
    if (call.error) {
        if (error) {
            *error = call.error;
        } else {
            g_error_free(call.error);
        }
    }
    return call.result;
}

static GVariant *strv(const char *const *v)
{ GVariantBuilder b; g_variant_builder_init(&b, G_VARIANT_TYPE("as")); for (; *v; ++v) g_variant_builder_add(&b, "s", *v); return g_variant_builder_end(&b); }
static GVariant *bytes(const uint8_t *p, size_t n)
{ return g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, p, n, sizeof(uint8_t)); }

static uint64_t monotonic_ns(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }
    return (uint64_t)ts.tv_sec * UINT64_C(1000000000) +
           (uint64_t)ts.tv_nsec;
}

static uint64_t pointer_interval(const struct otg_ble_hid *b)
{
    return b->pointer_interval_ns ? b->pointer_interval_ns : BLE_POINTER_INTERVAL_NS;
}

/* Carry a late poll (e.g. 8 ms for a 7.5 ms slot) into the next deadline.
 * After a longer stall or idle period, start a fresh cadence at the latest
 * position so missed slots never turn into a burst of catch-up reports. */
static bool take_motion_slot(uint64_t *slot_ns, uint64_t now, uint64_t interval_ns)
{
    uint64_t due = *slot_ns + interval_ns;
    if (*slot_ns && now < due) return false;
    *slot_ns = *slot_ns && now - due <= BLE_POINTER_POLL_NS ? due : now;
    return true;
}

static bool directed_set_interval(struct otg_ble_hid *b, uint16_t handle, uint64_t us);

static void latency_state(struct otg_ble_hid *b, bool ready)
{
    if (!ready) {
        b->pointer_pending = false;
        b->pointer_interval_ns = 0;
        b->last_ready_note_ns = 0;
    }
    if (b->latency_fd < 0) {
        if (ready) {
            fprintf(stderr, "INFO: BLE automatic interval tuning unavailable; pointer follows phone interval (use --ble-tune or verified multi-device mode for 7.5-15ms tuning)\n");
        }
        return;
    }
    if (ready) b->last_ready_note_ns = monotonic_ns();
    char message[96];
    int size = snprintf(message, sizeof(message), "%s:%s\n",
                         ready ? "ready" : "not-ready", b->adapter);
    if (size > 0 && (size_t)size < sizeof(message)) {
        (void)send(b->latency_fd, message, (size_t)size,
                   MSG_DONTWAIT | MSG_NOSIGNAL);
    }
}

static void latency_poll(struct otg_ble_hid *b)
{
    if (b->latency_fd < 0) {
        return;
    }
    char message[96];
    ssize_t size;
    while ((size = recv(b->latency_fd, message, sizeof(message) - 1,
                         MSG_DONTWAIT)) > 0) {
        message[size] = '\0';
        const char *prefix = "interval_us=";
        if (!g_str_has_prefix(message, prefix)) {
            continue;
        }
        char *end;
        uint64_t us = g_ascii_strtoull(message + strlen(prefix), &end, 10);
        uint16_t handle = UINT16_MAX;
        if (*end == ';' && g_str_has_prefix(end, ";handle=")) {
            char *handle_end;
            unsigned long value = strtoul(end + 8, &handle_end, 10);
            if (value >= 4096 || (handle_end[0] != '\n' && handle_end[0] != '\0'))
                continue;
            handle = (uint16_t)value;
            end = handle_end;
        }
        if ((*end != '\n' && *end != '\0') || us < 7500 || us > 4000000) {
            continue;
        }
        if (handle != UINT16_MAX) {
            (void)directed_set_interval(b, handle, us);
        } else {
            otg_ble_hid_set_interval(b, us);
        }
    }
}

void otg_ble_hid_set_interval(struct otg_ble_hid *b, uint64_t us)
{
    if (us < 7500 || us > 4000000) return;
    b->pointer_interval_ns = us * UINT64_C(1000);
    /* Pace to the observed connection, rather than imposing a separate 60Hz
     * ceiling that misses connection events on 7.5/12.5/15ms links. */
    fprintf(stderr, "INFO: BLE observed interval %.2fms; pointer pacing %.2fms\n",
            us / 1000.0, b->pointer_interval_ns / 1000000.0);
}

static int env_latency_fd(void)
{
    const char *value = getenv("OTG_BLE_LATENCY_FD");
    if (!value || !*value) {
        return -1;
    }
    char *end;
    long fd = strtol(value, &end, 10);
    if (*end || fd < 3 || fd > INT32_MAX) {
        return -1;
    }
    int type;
    socklen_t size = sizeof(type);
    if (getsockopt((int)fd, SOL_SOCKET, SO_TYPE, &type, &size) == 0 &&
        type == SOCK_DGRAM) {
        return (int)fd;
    }
    return -1;
}

bool otg_ble_hid_env_has_latency_fd(void)
{
    return env_latency_fd() >= 0;
}

bool otg_ble_hid_tuning_active(const struct otg_ble_hid *b)
{
    return b && b->latency_fd >= 0;
}

static void latency_init(struct otg_ble_hid *b)
{
    b->latency_fd = env_latency_fd();
}

static uint16_t hci_le16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (uint16_t)p[1] << 8);
}

static int hci_event_open(uint16_t index)
{
    int fd = socket(AF_BLUETOOTH, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, 1);
    if (fd < 0) return -1;
    struct { sa_family_t family; uint16_t index, channel; } address = { AF_BLUETOOTH, index, 0 };
    /* Match native HCI_FILTER ABI (including trailing padding). Read-only event
     * observation works without CAP_NET_ADMIN for Disconn Complete and LE Meta. */
    struct { uint32_t type_mask, event_mask[2]; uint16_t opcode; } filter = {
        .type_mask = 1u << 4,
        .event_mask = { 1u << 5, 1u << 30 },
        .opcode = 0
    };
    if (bind(fd, (struct sockaddr *)&address, sizeof(address)) ||
        setsockopt(fd, 0, 2, &filter, sizeof(filter))) {
        close(fd);
        return -1;
    }
    return fd;
}

static void hci_apply_peer_interval(struct otg_ble_hid *b)
{
    if (!b->channel_ready || !b->has_peer_handle ||
        b->peer_handle >= G_N_ELEMENTS(b->link_interval_ns))
        return;
    uint64_t interval_ns = b->link_interval_ns[b->peer_handle];
    if (!interval_ns || interval_ns == b->pointer_interval_ns)
        return;
    fprintf(stderr, "INFO: BLE actual interval=%.2fms latency=%u (passive monitor)\n",
            interval_ns / 1000000.0, b->link_latency[b->peer_handle]);
    otg_ble_hid_set_interval(b, interval_ns / 1000);
}

static void hci_event_packet(struct otg_ble_hid *b, const uint8_t *packet, size_t size)
{
    if (size < 3 || packet[0] != 4 || packet[2] != size - 3) return;
    uint8_t event = packet[1];
    const uint8_t *p = packet + 3;
    size -= 3;
    if (event == 5 && size == 4 && !p[0]) {
        uint16_t handle = hci_le16(p + 1);
        if (handle < G_N_ELEMENTS(b->link_interval_ns)) {
            b->link_interval_ns[handle] = 0;
            b->link_latency[handle] = 0;
            if (b->has_peer_handle && b->peer_handle == handle)
                b->pointer_interval_ns = 0;
        }
    } else if (event == 0x3e && size) {
        uint16_t handle = UINT16_MAX, interval = 0, latency = 0;
        if (p[0] == 1 && size == 19 && !p[1]) {
            handle = hci_le16(p + 2);
            interval = hci_le16(p + 12);
            latency = hci_le16(p + 14);
        } else if (p[0] == 10 && size == 31 && !p[1]) {
            handle = hci_le16(p + 2);
            interval = hci_le16(p + 24);
            latency = hci_le16(p + 26);
        } else if (p[0] == 3 && size == 10 && !p[1]) {
            handle = hci_le16(p + 2);
            interval = hci_le16(p + 4);
            latency = hci_le16(p + 6);
        } else {
            return;
        }
        uint64_t us = (uint64_t)interval * 1250u;
        if (handle >= G_N_ELEMENTS(b->link_interval_ns) || us < 7500 || us > 4000000)
            return;
        b->link_interval_ns[handle] = us * UINT64_C(1000);
        b->link_latency[handle] = latency;
        hci_apply_peer_interval(b);
    }
}

static void hci_event_poll(struct otg_ble_hid *b)
{
    if (!b->has_hci_event_fd || b->hci_event_fd < 0) return;
    uint8_t packet[260];
    ssize_t size;
    while ((size = recv(b->hci_event_fd, packet, sizeof(packet), MSG_DONTWAIT)) > 0)
        hci_event_packet(b, packet, (size_t)size);
}
static const char *path_for(const struct ble_object *o)
{
    static const char *const inputs[] = {ROOT "/hid/keys", ROOT "/hid/pointer", ROOT "/hid/touch", ROOT "/hid/wheel"};
    static const char *const refs[] = {ROOT "/hid/keys/reference", ROOT "/hid/pointer/reference",
                                       ROOT "/hid/touch/reference", ROOT "/hid/wheel/reference",
                                       ROOT "/hid/leds/reference"};
    switch (o->kind) {
    case BLE_ROOT: return ROOT;
    case BLE_SERVICE: return ROOT "/hid";
    case BLE_REPORT: return inputs[o->report];
    case BLE_MAP: return ROOT "/hid/map";
    case BLE_INFO: return ROOT "/hid/info";
    case BLE_LEDS: return ROOT "/hid/leds";
    case BLE_CONTROL: return ROOT "/hid/control";
    case BLE_REF: return refs[o->report];
    default: return BLE_ADV_PATH;
    }
}
static const char *iface_for(enum ble_kind k)
{ switch (k) { case BLE_ROOT:return "org.freedesktop.DBus.ObjectManager"; case BLE_SERVICE:return "org.bluez.GattService1"; case BLE_LEDS: case BLE_CONTROL: case BLE_REPORT: case BLE_MAP: case BLE_INFO:return "org.bluez.GattCharacteristic1"; case BLE_REF:return "org.bluez.GattDescriptor1"; default:return "org.bluez.LEAdvertisement1"; } }

/* Both layouts reserve the same contiguous range. Older Android HID hosts
 * narrow characteristic handles to eight bits while looking up the CCCD.
 * BlueZ reserves a CCCD after each input value handle. */
static uint16_t object_handle(const struct ble_object *o)
{
    const uint16_t base = o->b->legacy_handles ? 0x0040 : 0x0100;
    switch (o->kind) {
    case BLE_SERVICE: return base;
    case BLE_MAP: return base + 0x02;
    case BLE_INFO: return base + 0x04;
    case BLE_REPORT: return base + (uint16_t[]){0x06, 0x0a, 0x13, 0x17}[o->report];
    case BLE_REF: return base + (uint16_t[]){0x08, 0x0c, 0x15, 0x19, 0x0f}[o->report];
    case BLE_LEDS: return base + 0x0e;
    case BLE_CONTROL: return base + 0x11;
    default: return 0;
    }
}

static void reset_reports(struct otg_ble_hid *b)
{
    memset(b->values, 0, sizeof(b->values));
    b->pointer_pending = false;
    b->pointer_slot_ns = 0;
}

/* Pin the BlueZ identity address, not a transient advertising address. Never
 * switch a live GATT application's peer: its cached CCCs belong to that peer. */
bool otg_ble_hid_set_peer(struct otg_ble_hid *b, const char *address)
{
    if (!address || strlen(address) != 17) return false;
    char identity[18];
    for (unsigned i = 0; i < 17; ++i) {
        if (i % 3 == 2) {
            if (address[i] != ':') return false;
            identity[i] = ':';
        } else {
            if (!g_ascii_isxdigit(address[i])) return false;
            identity[i] = g_ascii_toupper(address[i]);
        }
    }
    identity[17] = 0;
    if (b->peer_address[0]) return !strcmp(b->peer_address, identity);
    memcpy(b->peer_address, identity, sizeof(identity));
    return true;
}

/* BlueZ may resolve Address to the identity address while retaining the D-Bus
 * path created for the original private address. The path is an opaque key,
 * not an authentication identifier, and can change across reconnections. */
static char *device_address(GDBusProxy *device)
{
    GVariant *value=g_dbus_proxy_get_cached_property(device,"Address");
    char *address=value && g_variant_is_of_type(value,G_VARIANT_TYPE_STRING) ?
                  g_variant_dup_string(value,NULL) : NULL;
    if(value)g_variant_unref(value);
    return address;
}

static char *dup_device_name(const struct otg_ble_hid *b, const char *path)
{
    if (!b->devices || !path) return NULL;
    GDBusInterface *iface = g_dbus_object_manager_get_interface(b->devices, path, "org.bluez.Device1");
    if (!iface) return NULL;
    GDBusProxy *device = G_DBUS_PROXY(iface);
    const char *properties[] = {"Name", "Alias"};
    char *name = NULL;
    for (size_t i = 0; i < G_N_ELEMENTS(properties) && !name; ++i) {
        GVariant *value = g_dbus_proxy_get_cached_property(device, properties[i]);
        if (value && g_variant_is_of_type(value, G_VARIANT_TYPE_STRING) &&
            *g_variant_get_string(value, NULL))
            name = g_variant_dup_string(value, NULL);
        g_clear_pointer(&value, g_variant_unref);
    }
    g_object_unref(iface);
    return name;
}

static bool read_kernel_links(struct otg_ble_hid *b, struct link_snapshot *links)
{
    struct hci_connections list = {.adapter=b->hci_index, .count=G_N_ELEMENTS(list.entries)};
    if (b->hci_fd < 0 || ioctl(b->hci_fd, HCI_GET_CONNECTIONS, &list) < 0 ||
        list.count >= G_N_ELEMENTS(list.entries)) return false;

    for (unsigned i=0;i<list.count;i++) {
        const struct hci_connection *entry=&list.entries[i];
        if (entry->type==HCI_ACL_LINK) links->classic=true;
        if (entry->type!=HCI_LE_LINK) continue;
        links->le_count++;
        links->peripheral=entry->state==HCI_LINK_CONNECTED && !(entry->mode & HCI_LINK_CENTRAL);
        const uint8_t *a=entry->address;
        snprintf(links->address,sizeof(links->address),"%02X:%02X:%02X:%02X:%02X:%02X",
                 a[5],a[4],a[3],a[2],a[1],a[0]);
        struct le_link *link=&links->entries[links->le_count-1];
        memcpy(link->address,links->address,sizeof(link->address));
        link->handle=entry->handle;
        link->peripheral=links->peripheral;
    }
    return true;
}

static bool matches_address(const char *air_address, const char *address, const char *path)
{
    if (address && !g_ascii_strcasecmp(address,air_address)) return true;
    /* The kernel can still report the on-air address of a resolved peer. */
    char object_id[18];
    memcpy(object_id,air_address,sizeof(object_id));
    for (unsigned i=2;i<17;i+=3) object_id[i]='_';
    const char *name=strrchr(path,'/');
    return name && g_str_has_prefix(name,"/dev_") && !g_ascii_strcasecmp(name+5,object_id);
}

#include "ble_directed.inc"

static bool subscriptions_safe(const struct otg_ble_hid *b)
{
    if (b->classic_connected) {
        for (unsigned n = 0; n < BLE_INPUT_COUNT; ++n)
            if (!b->verified_subscription[n] || b->foreign_subscription[n]) return false;
    }
    return true;
}

static bool all_notifying(const struct otg_ble_hid *b)
{
    return b->notifying[BLE_KEYBOARD] && b->notifying[BLE_POINTER] &&
           b->notifying[BLE_TOUCH] && b->notifying[BLE_WHEEL];
}

/* BlueZ 5.72 retains CCC subscriptions for bonded peers across disconnects;
 * StopNotify is NOT a physical-link disconnect notification. Gate readiness
 * on Device1 Connected/Paired and keep the service alive for cached CCCs. */
static void refresh_peer(struct otg_ble_hid *b)
{
    if (!b->devices) return;
    char *owner=g_dbus_object_manager_client_get_name_owner(G_DBUS_OBJECT_MANAGER_CLIENT(b->devices));
    if (!owner) {
        b->app_registered=false;b->peer_connected=false;
        b->peer_wait_reason="BlueZ unavailable";
        g_clear_pointer(&b->peer_path,g_free);
        for (unsigned i=0;i<BLE_INPUT_COUNT;i++) {
            g_clear_pointer(&b->subscription_path[i],g_free);
            b->verified_subscription[i]=false;
        }
        return;
    }
    g_free(owner);
    struct link_snapshot links={0};
    const bool have_links=b->read_links && b->read_links(b,&links);
    b->classic_connected=have_links && links.classic;
    GList *objects=g_dbus_object_manager_get_objects(b->devices);
    unsigned connected=0;
    char *candidate=NULL, *address=NULL;
    bool paired=false;
    for(GList *it=objects;it;it=it->next) {
        GDBusObject *object=it->data;
        const char *path=g_dbus_object_get_object_path(object);
        size_t prefix=strlen(b->adapter_path);
        if(strncmp(path,b->adapter_path,prefix) || path[prefix]!='/') continue;
        GDBusInterface *interface=g_dbus_object_get_interface(object,"org.bluez.Device1");
        if(!interface) continue;
        GVariant *value=g_dbus_proxy_get_cached_property(G_DBUS_PROXY(interface),"Connected");
        if(value && g_variant_get_boolean(value)) {
            char *current_address=device_address(G_DBUS_PROXY(interface));
            if (!have_links || (links.le_count==1 && links.peripheral && matches_address(links.address,current_address,path))) {
                connected++;g_free(candidate);candidate=g_strdup(path);
                g_free(address);address=g_steal_pointer(&current_address);
                GVariant *bond=g_dbus_proxy_get_cached_property(G_DBUS_PROXY(interface),"Paired");
                paired=bond && g_variant_get_boolean(bond);
                if(bond)g_variant_unref(bond);
            }
            g_free(current_address);
        }
        if(value)g_variant_unref(value);
        g_object_unref(interface);
    }
    g_list_free_full(objects,g_object_unref);
    const bool ambiguous=b->read_links && (!have_links || links.le_count>1 || connected>1);
    const bool unique=connected==1 && !ambiguous;
    const bool same=!b->peer_address[0] || (address && !g_ascii_strcasecmp(address,b->peer_address));
    b->peer_connected=unique && paired && same;
    if (b->peer_connected && have_links && links.le_count == 1 && links.peripheral) {
        b->has_peer_handle = true;
        b->peer_handle = links.entries[0].handle;
    } else {
        b->has_peer_handle = false;
        b->peer_handle = 0;
    }
    b->peer_wait_reason=b->read_links && !have_links ? "cannot verify adapter LE links; input blocked" :
        ambiguous || connected>1 ? "multiple LE links or ambiguous device identity; input blocked" :
        !connected ? "target LE peripheral link not connected" :
        !same ? "connected device identity does not match target" :
        !paired ? "connected LE object is not paired; another object's saved bond is not sufficient" : NULL;
    /* The CCC callback can precede the Paired property update. Keep the
     * candidate path for attribution and require peer_connected for input. */
    const char *path=unique && same ? candidate : NULL;
    if (!b->peer_connected) b->suspended=false;
    if(g_strcmp0(path,b->peer_path)) {
        b->suspended=false;
        g_free(b->peer_path);
        b->peer_path=g_strdup(path);
    }
    if(!b->peer_address[0]) {
        /* All notifications must belong to the same candidate before pinning
         * its paired identity. Drop incomplete evidence after it leaves. */
        for(unsigned i=0;i<BLE_INPUT_COUNT;i++) {
            if(g_strcmp0(b->subscription_path[i],path)) {
                g_clear_pointer(&b->subscription_path[i],g_free);
                b->verified_subscription[i]=false;
            }
        }
        if(b->peer_connected && b->app_registered && (!b->resident || b->session_enabled) &&
            all_notifying(b) && b->subscription_path[0] && b->subscription_path[1] &&
            b->subscription_path[2] && b->subscription_path[3] &&
           subscriptions_safe(b) && !b->suspended &&
           otg_ble_hid_set_peer(b,address)) {
            fprintf(stderr,"INFO: BLE selected paired phone %s\n",b->peer_address);
            for(unsigned i=0;i<BLE_INPUT_COUNT;i++)g_clear_pointer(&b->subscription_path[i],g_free);
        }
    }
    g_free(candidate);
    g_free(address);
}

static void release_subscribed(struct otg_ble_hid *b);

static void update_channel_state(struct otg_ble_hid *b)
{
    const char *reason=b->resident && !b->session_enabled ? "session idle" :
        !b->app_registered ? "GATT not registered" :
        !b->peer_connected ? (b->peer_wait_reason ? b->peer_wait_reason : "waiting for target connection") :
        !all_notifying(b) || (b->devices && !b->peer_address[0]) ?
            "waiting for keyboard, pointer, touchscreen and wheel subscriptions from the same phone" :
        !subscriptions_safe(b) ? "cannot associate all BLE HID subscriptions while classic Bluetooth is connected" :
        b->suspended ? "phone suspended HID input" : NULL;
    if(g_strcmp0(reason,b->wait_reason)) {
        if(reason)fprintf(stderr,"INFO: BLE waiting: %s\n",reason);
        b->wait_reason=reason;
    }
    bool ready = reason == NULL;
    if(ready==b->channel_ready) return;
    b->channel_ready=ready;
    /* A phone can retain its CCCs through disconnect. Deliver neutral state
     * on the verified link before the bridge can submit fresh actions. */
    release_subscribed(b);
    latency_state(b,ready);
    fprintf(stderr,"INFO: BLE HID input channel %s; pairing and GATT service retained\n",
            ready ? "ready" : "disconnected");
}

static bool load_adapter_alias(struct otg_ble_hid *b)
{
    if (b->original_alias) return true;
    GError *error = NULL;
    GVariant *reply = g_dbus_connection_call_sync(
        b->bus, BLUEZ, b->adapter_path, "org.freedesktop.DBus.Properties",
        "Get", g_variant_new("(ss)", "org.bluez.Adapter1", "Alias"), NULL,
        G_DBUS_CALL_FLAGS_NONE, -1, NULL, &error);
    if (!reply) {
        fprintf(stderr, "ERROR: cannot read Bluetooth adapter name: %s\n",
                error ? error->message : "unknown error");
        g_clear_error(&error);
        return false;
    }

    GVariant *value = NULL;
    g_variant_get(reply, "(v)", &value);
    const char *alias = value ? g_variant_get_string(value, NULL) : NULL;
    b->original_alias = alias ? g_strdup(alias) : NULL;
    if (value) {
        g_variant_unref(value);
    }
    g_variant_unref(reply);
    if (!b->original_alias) {
        fprintf(stderr, "ERROR: Bluetooth adapter returned no name\n");
        return false;
    }
    fprintf(stderr, "INFO: keeping Bluetooth adapter name \"%s\"\n",
            b->original_alias);
    return true;
}

static GVariant *props(const struct ble_object *o, const char *interface)
{
    struct otg_ble_hid *b=o->b; GVariantBuilder d; g_variant_builder_init(&d,G_VARIANT_TYPE("a{sv}"));
    if (o->kind==BLE_SERVICE) { g_variant_builder_add(&d,"{sv}","UUID",g_variant_new_string(HID_UUID)); g_variant_builder_add(&d,"{sv}","Primary",g_variant_new_boolean(TRUE)); }
    else if (o->kind==BLE_MAP) { g_variant_builder_add(&d,"{sv}","UUID",g_variant_new_string(MAP_UUID)); g_variant_builder_add(&d,"{sv}","Service",g_variant_new_object_path(ROOT "/hid")); g_variant_builder_add(&d,"{sv}","Flags",strv((const char*[]){"read","encrypt-read",NULL})); }
    else if (o->kind==BLE_INFO) { g_variant_builder_add(&d,"{sv}","UUID",g_variant_new_string(INFO_UUID)); g_variant_builder_add(&d,"{sv}","Service",g_variant_new_object_path(ROOT "/hid")); g_variant_builder_add(&d,"{sv}","Flags",strv((const char*[]){"read",NULL})); }
    else if (o->kind==BLE_REPORT) {
        const char *flags[]={"read","encrypt-read","notify","encrypt-notify",NULL};
        bool acquired=b->directed_owner && directed_acquired(b,o->report);
        g_variant_builder_add(&d,"{sv}","UUID",g_variant_new_string(CHAR_UUID));
        g_variant_builder_add(&d,"{sv}","Service",g_variant_new_object_path(ROOT "/hid"));
        g_variant_builder_add(&d,"{sv}","Flags",strv(flags));
        g_variant_builder_add(&d,"{sv}","Notifying",g_variant_new_boolean(acquired || b->notifying[o->report]));
        g_variant_builder_add(&d,"{sv}","NotifyAcquired",g_variant_new_boolean(acquired));
    }
    else if (o->kind==BLE_REF) { g_variant_builder_add(&d,"{sv}","UUID",g_variant_new_string(REF_UUID)); g_variant_builder_add(&d,"{sv}","Characteristic",g_variant_new_object_path(path_for(&(struct ble_object){b,o->report == BLE_LED_REF ? BLE_LEDS : BLE_REPORT,o->report}))); g_variant_builder_add(&d,"{sv}","Flags",strv((const char*[]){"read",NULL})); }
    else if (o->kind==BLE_LEDS || o->kind==BLE_CONTROL) {
        g_variant_builder_add(&d,"{sv}","UUID",g_variant_new_string(o->kind==BLE_LEDS ? CHAR_UUID : "00002a4c-0000-1000-8000-00805f9b34fb"));
        g_variant_builder_add(&d,"{sv}","Service",g_variant_new_object_path(ROOT "/hid"));
        g_variant_builder_add(&d,"{sv}","Flags",o->kind==BLE_LEDS ? strv((const char*[]){"read","encrypt-read","write","write-without-response","encrypt-write",NULL}) : strv((const char*[]){"write-without-response","encrypt-write",NULL}));
    }
    else if (o->kind==BLE_ADV) { g_variant_builder_add(&d,"{sv}","Type",g_variant_new_string("peripheral")); g_variant_builder_add(&d,"{sv}","ServiceUUIDs",strv((const char*[]){HID_UUID,NULL})); g_variant_builder_add(&d,"{sv}","LocalName",g_variant_new_string(b->original_alias ? b->original_alias : "")); g_variant_builder_add(&d,"{sv}","Appearance",g_variant_new_uint16(0x03c0)); }
    if (object_handle(o)) g_variant_builder_add(&d,"{sv}","Handle",g_variant_new_uint16(object_handle(o)));
    (void)interface; return g_variant_builder_end(&d);
}

static void changed(struct otg_ble_hid *b, int report)
{
    if (b->directed_owner) return;
    char *owner = NULL;
    if (b->devices) {
        refresh_peer(b);
        if (!b->peer_connected || !b->peer_address[0] || !subscriptions_safe(b)) return;
        owner = g_dbus_object_manager_client_get_name_owner(G_DBUS_OBJECT_MANAGER_CLIENT(b->devices));
        if (!owner) return;
    }
    struct ble_object o={b,BLE_REPORT,report};
    GVariantBuilder d; g_variant_builder_init(&d,G_VARIANT_TYPE("a{sv}"));
    size_t skip = report == BLE_TOUCH;
    const size_t size = ble_report_size(ble_report_id(report));
    g_variant_builder_add(&d,"{sv}","Value",bytes(b->values[report]+skip,size-skip));
    /* Input reports are private to BlueZ, never broadcast on the system bus. */
    g_dbus_connection_emit_signal(b->bus,owner,path_for(&o),"org.freedesktop.DBus.Properties",
        "PropertiesChanged",g_variant_new("(s@a{sv}@as)","org.bluez.GattCharacteristic1",
        g_variant_builder_end(&d),g_variant_new_strv(NULL,0)),NULL);
    g_free(owner);
}

static void release_subscribed(struct otg_ble_hid *b)
{
    reset_reports(b);
    if (!b->bus || !b->peer_connected || !subscriptions_safe(b)) return;
    for (int i=0;i<BLE_INPUT_COUNT;i++) if (b->notifying[i]) changed(b,i);
}

static bool target_options(struct otg_ble_hid *b, GVariant *options)
{
    if (b->devices) refresh_peer(b);
    if (!b->devices && !b->peer_address[0] && !b->peer_path) return true;
    if (!b->peer_connected || !b->peer_path) return false;
    const char *device = NULL, *link = NULL;
    if (g_variant_lookup(options,"link","&s",&link) && strcmp(link,"LE")) return false;
    return g_variant_lookup(options,"device","&o",&device) && !strcmp(device,b->peer_path);
}

static void observe_subscription(struct otg_ble_hid *b, unsigned report, GVariant *options)
{
    const char *device = NULL, *link = NULL;
    refresh_peer(b);
    if (!g_variant_lookup(options,"link","&s",&link) || strcmp(link,"LE") ||
        !g_variant_lookup(options,"device","&o",&device) || g_strcmp0(device,b->peer_path)) {
        /* A foreign CCC may survive disconnect. Only StopNotify (last CCC
         * removed) clears this evidence while the GATT service is alive. */
        b->foreign_subscription[report]=true;
        return;
    }
    b->verified_subscription[report]=true;
    if (!b->peer_address[0]) {
        g_free(b->subscription_path[report]);
        b->subscription_path[report]=g_strdup(device);
    }
}

static void start_notify(struct otg_ble_hid *b, unsigned report)
{
    if (b->devices && !b->peer_address[0] && !b->verified_subscription[report]) {
        refresh_peer(b);
        g_free(b->subscription_path[report]);
        b->subscription_path[report] = b->classic_connected ? NULL : g_strdup(b->peer_path);
    }
    b->notifying[report] = true;
    fprintf(stderr, "INFO: BLE input report %u subscribed\n", ble_report_id(report));
    changed(b, report);
}

static void method(GDBusConnection *c,const gchar *sender,const gchar *path,const gchar *iface,const gchar *name,GVariant *p,GDBusMethodInvocation *inv,gpointer user)
{
    struct ble_object *o=user; struct otg_ble_hid *b=o->b;
    if (b->devices) {
        char *owner=g_dbus_object_manager_client_get_name_owner(G_DBUS_OBJECT_MANAGER_CLIENT(b->devices));
        bool allowed=owner && sender && !strcmp(owner,sender) &&
                     (!b->directed_owner || !strcmp(b->directed_owner,owner));
        g_free(owner);
        if(!allowed) {
            g_dbus_method_invocation_return_dbus_error(inv,"org.bluez.Error.NotAuthorized","BlueZ only");return;
        }
    }
    if (b->directed_owner && directed_method(o,name,p,inv)) return;
    if (o->kind==BLE_ROOT && !strcmp(name,"GetManagedObjects")) { GVariantBuilder top; g_variant_builder_init(&top,G_VARIANT_TYPE("a{oa{sa{sv}}}")); for (int i=1;i<BLE_OBJECT_COUNT-1;i++) { struct ble_object *x=&b->objects[i]; if (!x->b) continue; GVariantBuilder interfaces; g_variant_builder_init(&interfaces,G_VARIANT_TYPE("a{sa{sv}}")); g_variant_builder_add_value(&interfaces,g_variant_new_dict_entry(g_variant_new_string(iface_for(x->kind)),props(x,iface_for(x->kind)))); g_variant_builder_add_value(&top,g_variant_new_dict_entry(g_variant_new_object_path(path_for(x)),g_variant_builder_end(&interfaces))); } g_dbus_method_invocation_return_value(inv,g_variant_new("(@a{oa{sa{sv}}})",g_variant_builder_end(&top))); return; }
    if (!strcmp(iface,"org.freedesktop.DBus.Properties") && !strcmp(name,"GetAll")) { const char *which; g_variant_get(p,"(&s)",&which); g_dbus_method_invocation_return_value(inv,g_variant_new("(@a{sv})",props(o,which))); return; }
    if (o->kind==BLE_ADV && !strcmp(name,"Release")) { g_dbus_method_invocation_return_value(inv,NULL); return; }
    if ((o->kind==BLE_MAP || o->kind==BLE_INFO || o->kind==BLE_REF || o->kind==BLE_REPORT || o->kind==BLE_LEDS) && !strcmp(name,"ReadValue")) {
        const uint8_t info[]={0x11,1,0,2};
        const bool output = o->report == BLE_LED_REF;
        const uint8_t ref[]={output ? AOA_HID_ID_KEYBOARD : ble_report_id(o->report), output ? 2 : 1};
        const uint8_t *value; size_t size;
        if(o->kind==BLE_MAP){value=b->report_map;size=b->report_map_size;}
        else if(o->kind==BLE_INFO){value=info;size=sizeof(info);}
        else if(o->kind==BLE_REF){value=ref;size=sizeof(ref);}
        else if(o->kind==BLE_LEDS){value=&b->leds;size=1;}
        else {size_t skip=o->report==BLE_TOUCH;value=b->values[o->report]+skip;size=ble_report_size(ble_report_id(o->report))-skip;}
        GVariant *options=g_variant_get_child_value(p,0); guint16 offset=0;
        bool allowed=(o->kind!=BLE_REPORT && o->kind!=BLE_LEDS) || target_options(b,options);
        g_variant_lookup(options,"offset","q",&offset); g_variant_unref(options);
        if(!allowed){g_dbus_method_invocation_return_dbus_error(inv,"org.bluez.Error.NotAuthorized","wrong target");return;}
        if(offset>size){g_dbus_method_invocation_return_dbus_error(inv,"org.bluez.Error.InvalidOffset","offset exceeds value");return;}
        g_dbus_method_invocation_return_value(inv,g_variant_new("(@ay)",bytes(value ? value+offset : NULL,size-offset))); return;
    }
    if (o->kind==BLE_REPORT && !strcmp(name,"AcquireNotify")) {
        GVariant *options=g_variant_get_child_value(p,0);
        observe_subscription(b,o->report,options);
        g_variant_unref(options);
        /* On BlueZ the local AcquireNotify callback has the device and bearer,
         * unlike StartNotify. Keep CCC handling on the normal notification
         * path so a bonded phone can reconnect without acquiring a new FD. */
        g_dbus_method_invocation_return_dbus_error(inv,"org.bluez.Error.NotSupported","Use StartNotify");
        return;
    }
    if (o->kind==BLE_REPORT && !strcmp(name,"StartNotify")) {
        start_notify(b,o->report);
        g_dbus_method_invocation_return_value(inv,NULL);return;
    }
    if (o->kind==BLE_REPORT && !strcmp(name,"StopNotify")) {
        b->notifying[o->report]=false;
        b->verified_subscription[o->report]=false;
        b->foreign_subscription[o->report]=false;
        g_clear_pointer(&b->subscription_path[o->report],g_free);
        update_channel_state(b);
        fprintf(stderr,"INFO: BLE input report %u unsubscribed\n",ble_report_id(o->report));
        g_dbus_method_invocation_return_value(inv,NULL);return;
    }
    if ((o->kind==BLE_LEDS || o->kind==BLE_CONTROL) && !strcmp(name,"WriteValue")) {
        GVariant *v,*options; g_variant_get(p,"(@ay@a{sv})",&v,&options);
        gsize size; const uint8_t *value=g_variant_get_fixed_array(v,&size,1);
        guint16 offset=0; g_variant_lookup(options,"offset","q",&offset);
        bool valid=target_options(b,options) && !offset && size==1 && (o->kind==BLE_LEDS || value[0]<=1);
        if(valid){if(o->kind==BLE_LEDS)b->leds=value[0];else {b->suspended=value[0]==0;update_channel_state(b);}}
        g_variant_unref(options);g_variant_unref(v);
        if(!valid){g_dbus_method_invocation_return_dbus_error(inv,"org.bluez.Error.InvalidArguments","expected one valid byte at offset zero");return;}
        g_dbus_method_invocation_return_value(inv,NULL);return;
    }
    g_dbus_method_invocation_return_dbus_error(inv,"org.bluez.Error.NotSupported","unsupported operation");
    (void)c;(void)sender;(void)path;
}

static const GDBusInterfaceVTable vtable={.method_call=method,.get_property=NULL,.set_property=NULL};
static bool register_objects(struct otg_ble_hid *b)
{
    struct ble_object objects[] = {
        {b,BLE_ROOT,0}, {b,BLE_SERVICE,0}, {b,BLE_MAP,0}, {b,BLE_INFO,0},
        {b,BLE_REPORT,BLE_KEYBOARD}, {b,BLE_REPORT,BLE_POINTER}, {b,BLE_REF,BLE_KEYBOARD},
        {b,BLE_REF,BLE_POINTER}, {b,BLE_LEDS,0}, {b,BLE_REF,BLE_LED_REF}, {b,BLE_CONTROL,0},
        {b,BLE_REPORT,BLE_TOUCH}, {b,BLE_REF,BLE_TOUCH},
        {b,BLE_REPORT,BLE_WHEEL}, {b,BLE_REF,BLE_WHEEL}, {b,BLE_ADV,0}
    };
    _Static_assert(G_N_ELEMENTS(objects) == BLE_OBJECT_COUNT, "GATT object count");
    memcpy(b->objects,objects,sizeof(objects));
    reset_reports(b);
    for (unsigned i=0;i<BLE_OBJECT_COUNT;i++) {
        struct ble_object *o=&b->objects[i];
        GError *error=NULL;
        b->registrations[i]=g_dbus_connection_register_object(b->bus,path_for(o),
            g_dbus_node_info_lookup_interface(node_info,iface_for(o->kind)),&vtable,o,NULL,&error);
        if (!b->registrations[i]) {
            fprintf(stderr,"ERROR: BLE object registration: %s\n",error->message);
            g_clear_error(&error);
            return false;
        }
    }
    return true;
}

static bool start_advertisement(struct otg_ble_hid *b)
{
    GError *error=NULL;
    GVariant *reply=call_wait(b,BLE_ADV_MANAGER,"RegisterAdvertisement",
        g_variant_new("(o@a{sv})",BLE_ADV_PATH,g_variant_new_array(G_VARIANT_TYPE("{sv}"),NULL,0)),&error);
    if(!reply){fprintf(stderr,"ERROR: BlueZ RegisterAdvertisement: %s\n",error?error->message:"unknown error");g_clear_error(&error);return false;}
    g_variant_unref(reply);b->adv_registered=true;return true;
}

static bool advertisement_absent(const GError *error)
{
    if (!error) return false;
    char *name = g_dbus_error_get_remote_error(error);
    bool absent = !g_strcmp0(name, "org.bluez.Error.DoesNotExist");
    g_free(name);
    return absent;
}

static bool stop_advertisement(struct otg_ble_hid *b)
{
    if (!b->adv_registered) return true;
    GError *error = NULL;
    GVariant *reply = call_wait(b, BLE_ADV_MANAGER, "UnregisterAdvertisement",
                                g_variant_new("(o)", BLE_ADV_PATH), &error);
    bool stopped = reply || advertisement_absent(error);
    if (stopped) b->adv_registered = false;
    else fprintf(stderr, "ERROR: cannot stop BLE advertisement: %s\n", error->message);
    g_clear_pointer(&reply, g_variant_unref);
    g_clear_error(&error);
    return stopped;
}

static void directed_advertisement_call(struct otg_ble_hid *b, enum adv_operation operation)
{
    bool removing = operation == ADV_REMOVE;
    b->adv_operation = operation;
    if (!removing) {
        /* A timeout can precede BlueZ's reply. Treat the advertisement as
         * potentially registered so retry and teardown remove our instance. */
        b->adv_registered = true;
        b->adv_rearm = false;
    }
    g_dbus_connection_call(b->bus, b->directed_owner, b->adapter_path, BLE_ADV_MANAGER,
        removing ? "UnregisterAdvertisement" : "RegisterAdvertisement",
        removing ? g_variant_new("(o)", BLE_ADV_PATH)
                 : g_variant_new("(o@a{sv})", BLE_ADV_PATH, g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0)),
        NULL, G_DBUS_CALL_FLAGS_NONE, BLE_ADV_TIMEOUT_MS, NULL, call_finished, &b->adv_call);
}

static bool directed_advertisement_result(struct otg_ble_hid *b)
{
    struct pending_call *call = &b->adv_call;
    bool removing = b->adv_operation == ADV_REMOVE;
    bool ok = call->result || (removing && advertisement_absent(call->error));
    if (ok) b->adv_registered = !removing;
    else fprintf(stderr, "WARN: cannot %s BLE advertisement: %s\n",
                 removing ? "remove" : "re-register", call->error->message);
    g_clear_pointer(&call->result, g_variant_unref);
    g_clear_error(&call->error);
    call->done = false;
    b->adv_operation = ADV_NONE;
    return ok;
}

static void poll_directed_advertisement(struct otg_ble_hid *b, uint64_t now)
{
    bool available = b->session_enabled && b->adv_peripherals < G_N_ELEMENTS(b->routes);
    if (b->adv_operation != ADV_NONE) {
        if (!b->adv_call.done) return;
        enum adv_operation operation = b->adv_operation;
        if (directed_advertisement_result(b)) {
            if (operation == ADV_REMOVE && available)
                directed_advertisement_call(b, ADV_REGISTER);
            else if (operation == ADV_REGISTER)
                fprintf(stderr, "INFO: BLE advertisement re-registered for another connection\n");
            return;
        }
        b->adv_rearm = available || (b->session_enabled && b->adv_registered);
        b->adv_next_ns = now + BLE_ADV_RETRY_DELAY_NS;
    }
    if (!b->session_enabled || (!available && !b->adv_registered) || !b->adv_rearm ||
        !b->adv_attempts || now < b->adv_next_ns) return;
    --b->adv_attempts;
    b->adv_rearm = false;
    directed_advertisement_call(b, b->adv_registered ? ADV_REMOVE : ADV_REGISTER);
}

static void drain_directed_advertisement(struct otg_ble_hid *b)
{
    b->adv_rearm = false;
    if (b->adv_operation == ADV_NONE) return;
    while (!b->adv_call.done) g_main_context_iteration(NULL, TRUE);
    (void)directed_advertisement_result(b);
}

static bool register_blueZ(struct otg_ble_hid *b)
{
    GError *error=NULL;
    GVariant *reply=call_wait(b,"org.bluez.GattManager1","RegisterApplication",
        g_variant_new("(o@a{sv})",ROOT,g_variant_new_array(G_VARIANT_TYPE("{sv}"),NULL,0)),&error);
    if(!reply){fprintf(stderr,"ERROR: BlueZ RegisterApplication: %s\n",error?error->message:"unknown error");g_clear_error(&error);return false;}
    g_variant_unref(reply);b->app_registered=true;
    fprintf(stderr,"INFO: BLE GATT application registered%s\n",b->directed_owner?" (directed multi-device)":"");
    return b->resident || start_advertisement(b);
}

bool otg_ble_hid_set_session(struct otg_ble_hid *b, bool enabled)
{
    if(!b->resident)return false;
    if(enabled) {
        if(b->session_enabled)return true;
        if(!b->app_registered || !load_adapter_alias(b))return false;
        if(!start_advertisement(b))return false;
        reset_reports(b);b->pointer_interval_ns=0;b->suspended=false;
        b->session_enabled=true;
        if (!b->directed_owner) update_channel_state(b);
        return true;
    }
    /* Going idle releases subscribed inputs while GATT is still registered. */
    b->session_enabled=false;b->pointer_interval_ns=0;
    if (!b->directed_owner) update_channel_state(b);
    drain_directed_advertisement(b);
    bool ok=stop_advertisement(b);
    fprintf(stderr,"%s: BLE session %s; inputs released, GATT registration retained\n",
            ok?"INFO":"ERROR",ok?"idle":"cleanup incomplete");
    return ok;
}

static bool reg(void *ctx,uint16_t id,const uint8_t *desc,uint16_t size)
{
    struct otg_ble_hid *b=ctx;
    int n=ble_input_index(id);
    if (n<0 || n>=BLE_BRIDGE_INPUT_COUNT) return false;
    uint8_t collection[BLE_REPORT_MAP_MAX];
    size_t length=ble_hogp_descriptor(id,desc,size,collection);
    if (!length) return false;
    if (b->app_registered)
        return b->pending_size[n]==length && !memcmp(b->pending_desc[n],collection,length);
    uint8_t *copy=malloc(length);
    if (!copy) return false;
    memcpy(copy,collection,length);
    free(b->pending_desc[n]);
    b->pending_desc[n]=copy;
    b->pending_size[n]=(uint16_t)length;
    /* The bridge and both resident paths register touch last. If an earlier
     * attempt failed, finish receiving this client's set before publishing. */
    if (n!=BLE_TOUCH) return true;
    length=ble_wheel_hogp_descriptor(collection);
    copy=malloc(length);
    if (!copy) return false;
    memcpy(copy,collection,length);
    free(b->pending_desc[BLE_WHEEL]);
    b->pending_desc[BLE_WHEEL]=copy;
    b->pending_size[BLE_WHEEL]=(uint16_t)length;
    size_t total=0;
    for (unsigned i=0;i<BLE_INPUT_COUNT;i++) {
        if (!b->pending_desc[i]) return false;
        total+=b->pending_size[i];
    }
    if (total>BLE_REPORT_MAP_MAX) return false;
    uint8_t *map=malloc(total);
    if (!map) return false;
    size_t pos=0;
    for (unsigned i=0;i<BLE_INPUT_COUNT;i++) {
        memcpy(map+pos,b->pending_desc[i],b->pending_size[i]);
        pos+=b->pending_size[i];
    }
    free(b->report_map);
    b->report_map=map;
    b->report_map_size=pos;
    return register_blueZ(b);
}

/* Only coordinates may be replaced. Button, range and wheel transitions are
 * ordering barriers, including a release to zero buttons. Drag motion with
 * unchanged buttons can be coalesced just like hover motion. */
static bool queue_motion(struct otg_ble_hid *b, int input, const uint8_t *data, uint64_t now)
{
    bool motion = ble_coordinate_motion(input,b->values[input],data);
    memcpy(b->values[input], data, ble_report_size(ble_report_id(input)));
    b->pending_input = input;
    if (motion && !take_motion_slot(&b->pointer_slot_ns, now, pointer_interval(b))) {
        b->pointer_pending = true;
        return false;
    }
    b->pointer_pending = false;
    if (!motion && input != BLE_KEYBOARD) b->pointer_slot_ns = now;
    return true;
}

static bool pointer_due(struct otg_ble_hid *b, uint64_t now)
{
    if ((b->resident && !b->session_enabled) ||
         !b->app_registered || !all_notifying(b) ||
        b->suspended) {
        b->pointer_pending = false;
        return false;
    }
    if (!b->pointer_pending || !take_motion_slot(&b->pointer_slot_ns, now, pointer_interval(b))) {
        return false;
    }
    b->pointer_pending = false;
    return true;
}

static bool send_report(void *ctx, uint16_t id, const uint8_t *data,
                         uint16_t size)
{
    struct otg_ble_hid *b = ctx;
    if (!ble_valid_report(id,data,size) || !b->channel_ready) {
        return false;
    }
    if (id == AOA_HID_ID_MOUSE && ble_has_wheel(data)) {
        uint8_t pointer[OTG_POINTER_REPORT_SIZE];
        uint8_t wheel[OTG_WHEEL_REPORT_SIZE];
        ble_split_wheel_report(data, pointer, wheel);
        bool pointer_changed = memcmp(b->values[BLE_POINTER], pointer, sizeof(pointer)) != 0;
        if (b->pointer_pending && b->pending_input != BLE_POINTER)
            changed(b, b->pending_input);
        if (b->pointer_pending && b->pending_input == BLE_POINTER)
            pointer_changed = true;
        b->pointer_pending = false;
        uint64_t now = monotonic_ns();
        if (pointer_changed) {
            memcpy(b->values[BLE_POINTER], pointer, sizeof(pointer));
            changed(b, BLE_POINTER);
        }
        memcpy(b->values[BLE_WHEEL], wheel, sizeof(wheel));
        b->pointer_slot_ns = now;
        changed(b, BLE_WHEEL);
        return true;
    }
    int input = ble_input_index(id);
    if (b->pointer_pending && (input != b->pending_input || !ble_coordinate_motion(input,b->values[input],data)))
        changed(b,b->pending_input);
    if (queue_motion(b,input,data,monotonic_ns())) changed(b,input);
    return true;
}

static bool poll_ble(void *ctx)
{
    struct otg_ble_hid *b = ctx;
    while (g_main_context_pending(NULL)) {
        g_main_context_iteration(NULL, FALSE);
    }
    if (b->directed_owner) {
        if (!directed_poll(b)) return false;
        latency_poll(b);
        poll_directed_advertisement(b, monotonic_ns());
        return true;
    }
    refresh_peer(b);
    update_channel_state(b);
    latency_poll(b);
    hci_event_poll(b);
    uint64_t now = monotonic_ns();
    if (b->latency_fd < 0) hci_apply_peer_interval(b);
    else if (b->channel_ready && now - b->last_ready_note_ns >= UINT64_C(100000000))
        latency_state(b, true);
    if (pointer_due(b, now)) {
        changed(b, b->pending_input);
    }
    return b->app_registered;
}
static bool ready_ble(void *ctx){struct otg_ble_hid*b=ctx;return b->channel_ready;}
static const char *identity_ble(void *ctx)
{
    const struct otg_ble_hid *b = ctx;
    return b && b->channel_ready && b->peer_address[0] ? b->peer_address : NULL;
}

char *otg_ble_hid_dup_peer_name(const struct otg_ble_hid *b)
{
    return b && b->channel_ready ? dup_device_name(b, b->peer_path) : NULL;
}
static void close_ble(void *ctx)
{
    struct otg_ble_hid *b=ctx;
    if (!b) return;
    if (b->channel_ready) release_subscribed(b);
    b->channel_ready=false;
    b->session_enabled=false;
    drain_directed_advertisement(b);
    (void)stop_advertisement(b);
    if (b->app_registered) {
        GVariant *reply=call_wait(b,"org.bluez.GattManager1","UnregisterApplication",
                                  g_variant_new("(o)",ROOT),NULL);
        g_clear_pointer(&reply,g_variant_unref);
        b->app_registered=false;
    }
    for (int i=0;i<BLE_OBJECT_COUNT;i++) if (b->registrations[i]) {
        g_dbus_connection_unregister_object(b->bus,b->registrations[i]);
        b->registrations[i]=0;
    }
}
static const struct otg_hid_transport_ops OPS={reg,send_report,poll_ble,ready_ble,close_ble,identity_ble,NULL,false};
const struct otg_hid_transport_ops*otg_ble_hid_ops(void){return &OPS;}
static bool init_mode(struct otg_ble_hid *b,const char *adapter,bool resident,bool legacy_handles)
{
    memset(b,0,sizeof(*b));b->resident=resident;
    b->legacy_handles=legacy_handles;
    b->hci_fd=-1;
    latency_init(b);
    b->adapter=g_strdup(adapter ? adapter : "hci0");
    if(!b->adapter)return false;
    if (!g_str_has_prefix(b->adapter,"hci") || !g_ascii_isdigit(b->adapter[3])) return false;
    char *end;
    const unsigned long index=strtoul(b->adapter+3,&end,10);
    if (*end || index>=UINT16_MAX) return false;
    b->hci_index=(uint16_t)index;
    b->hci_fd=socket(AF_BLUETOOTH,SOCK_RAW|SOCK_CLOEXEC,1);
    b->hci_event_fd = b->latency_fd < 0 ? hci_event_open(b->hci_index) : -1;
    b->has_hci_event_fd = b->hci_event_fd >= 0;
    b->read_links=read_kernel_links;
    b->adapter_path=g_strdup_printf("/org/bluez/%s",b->adapter);
    GError *error=NULL;
    b->bus=g_bus_get_sync(G_BUS_TYPE_SYSTEM,NULL,&error);
    if(!b->bus){fprintf(stderr,"ERROR: system D-Bus: %s\n",error->message);g_clear_error(&error);return false;}
    b->devices=g_dbus_object_manager_client_new_sync(b->bus,
        G_DBUS_OBJECT_MANAGER_CLIENT_FLAGS_DO_NOT_AUTO_START,BLUEZ,"/",NULL,NULL,NULL,NULL,&error);
    if(!b->devices){fprintf(stderr,"ERROR: BlueZ device monitor: %s\n",error->message);g_clear_error(&error);return false;}
    if(!load_adapter_alias(b))return false;
    node_info=g_dbus_node_info_new_for_xml(xml,&error);
    if(!node_info){g_clear_error(&error);return false;}
    return register_objects(b);
}
static struct otg_ble_hid *create_hid(const char *adapter, bool resident, bool legacy_handles)
{
    struct otg_ble_hid *b = calloc(1, sizeof(*b));
    if (b && !init_mode(b, adapter, resident, legacy_handles)) {
        otg_ble_hid_destroy(b);
        return NULL;
    }
    return b;
}

struct otg_ble_hid *otg_ble_hid_create_resident(const char *adapter, bool legacy_handles)
{
    return create_hid(adapter, true, legacy_handles);
}

static char *instance_owner(GDBusConnection *bus,const char *instance)
{
    if (!instance || !bus) return NULL;
    /* The helper compares /proc/PID/exe with a known fixed build before
     * recording the bus ID and unique owner in root-owned /run. */
    char *verified=NULL;
    if (!g_file_get_contents("/run/deskflow-bridge-bluez-directed",&verified,NULL,NULL)) return NULL;
    bool matches=!strcmp(instance,g_strchomp(verified));
    g_free(verified);
    if (!matches) return NULL;
    const char *dbus="org.freedesktop.DBus", *path="/org/freedesktop/DBus";
    GVariant *id=g_dbus_connection_call_sync(bus,dbus,path,dbus,"GetId",NULL,
        G_VARIANT_TYPE("(s)"),0,2000,NULL,NULL);
    GVariant *name=g_dbus_connection_call_sync(bus,dbus,path,dbus,"GetNameOwner",
        g_variant_new("(s)",BLUEZ),G_VARIANT_TYPE("(s)"),0,2000,NULL,NULL);
    char *result=NULL;
    if (id && name) {
        const char *guid,*owner;
        g_variant_get(id,"(&s)",&guid);
        g_variant_get(name,"(&s)",&owner);
        char *actual=g_strdup_printf("%s/%s",guid,owner);
        if (!strcmp(actual,instance)) result=g_strdup(owner);
        g_free(actual);
    }
    g_clear_pointer(&id,g_variant_unref);
    g_clear_pointer(&name,g_variant_unref);
    return result;
}

bool otg_ble_instance_matches(const char *instance)
{
    GDBusConnection *bus=g_bus_get_sync(G_BUS_TYPE_SYSTEM,NULL,NULL);
    char *owner=instance_owner(bus,instance);
    bool ok=owner!=NULL;
    g_free(owner);
    g_clear_object(&bus);
    return ok;
}

bool otg_ble_verified_instance(char *token,size_t capacity)
{
    char *marker=NULL;
    if (!g_file_get_contents("/run/deskflow-bridge-bluez-directed",&marker,NULL,NULL)) return false;
    g_strchomp(marker);
    bool valid=strlen(marker)<capacity && otg_ble_instance_matches(marker);
    if (valid) g_strlcpy(token,marker,capacity);
    g_free(marker);
    return valid;
}

struct otg_ble_hid *otg_ble_hid_create_directed(const char *adapter,bool legacy_handles,
                                                const char *instance)
{
    struct otg_ble_hid *b=create_hid(adapter,true,legacy_handles);
    if (b && !(b->directed_owner=instance_owner(b->bus,instance))) {
        otg_ble_hid_destroy(b);
        return NULL;
    }
    return b;
}

struct otg_ble_hid *otg_ble_hid_create(const char *adapter, bool legacy_handles)
{
    return create_hid(adapter, false, legacy_handles);
}
void otg_ble_hid_destroy(struct otg_ble_hid *b)
{
    if (!b) return;
    close_ble(b);
    for (unsigned i=0;i<G_N_ELEMENTS(b->routes);i++) directed_free(b->routes[i]);
    g_free(b->directed_owner);
    if (b->latency_fd>=0) close(b->latency_fd);
    if (b->has_hci_event_fd && b->hci_event_fd>=0) close(b->hci_event_fd);
    if (b->hci_fd>=0) close(b->hci_fd);
    for (unsigned i=0;i<BLE_INPUT_COUNT;i++) {
        free(b->pending_desc[i]);
        g_free(b->subscription_path[i]);
    }
    free(b->report_map);
    g_clear_object(&b->devices);
    g_clear_object(&b->bus);
    g_free(b->adapter_path);
    g_free(b->adapter);
    g_free(b->peer_path);
    g_free(b->original_alias);
    free(b);
}
const char*otg_ble_hid_adapter(const struct otg_ble_hid*b){return b?b->adapter:NULL;}
const char *otg_ble_hid_identity(const struct otg_ble_hid *b)
{ return b && b->peer_address[0] ? b->peer_address : NULL; }

uint32_t otg_ble_hid_observed_interval_us(const struct otg_ble_hid *b)
{
    if (!b) return 0;
    if (b->directed_owner) {
        uint64_t best_ns = 0;
        for (unsigned i = 0; i < G_N_ELEMENTS(b->routes); ++i) {
            const struct otg_ble_route *r = b->routes[i];
            if (r && r->ready && r->pointer_interval_ns > best_ns)
                best_ns = r->pointer_interval_ns;
        }
        return (uint32_t)(best_ns / 1000);
    }
    return b->channel_ready ? (uint32_t)(b->pointer_interval_ns / 1000) : 0;
}
#endif
