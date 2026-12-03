/* Nintendo's GameCube controller adapter (WUP-028, 057e:0337) read directly over USB on Linux, as Dolphin
 * does (gcadapter.h). Distro SDL2 builds (Ubuntu / Pop!_OS 24.04's 2.30) have no libusb in them, and the
 * adapter's hidraw node is root-only, so SDL sees nothing; the USB device node is what Dolphin's and the
 * Melee launchers' udev rules open up, so reading it here works wherever those already work.
 * libusb-1.0 is loaded at run time (no build dependency; without it the adapter is just not read).
 * A thread waits on the adapter's reports (a few ms apart) and keeps the latest per port. */
#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "gcadapter.h"
#include "../runtime/rt.h"

/* the parts of libusb-1.0's API used here (its ABI has been stable since 1.0.0) */
typedef struct libusb_context libusb_context;
typedef struct libusb_device libusb_device;
typedef struct libusb_device_handle libusb_device_handle;
typedef struct {
    uint8_t bLength, bDescriptorType;
    uint16_t bcdUSB;
    uint8_t bDeviceClass, bDeviceSubClass, bDeviceProtocol, bMaxPacketSize0;
    uint16_t idVendor, idProduct, bcdDevice;
    uint8_t iManufacturer, iProduct, iSerialNumber, bNumConfigurations;
} usb_desc;
enum { E_ACCESS = -3, E_NO_DEVICE = -4, E_BUSY = -6, E_TIMEOUT = -7, E_NOT_SUPPORTED = -12 };

static struct {
    int (*init)(libusb_context **);
    ssize_t (*get_device_list)(libusb_context *, libusb_device ***);
    void (*free_device_list)(libusb_device **, int);
    int (*get_device_descriptor)(libusb_device *, usb_desc *);
    int (*open)(libusb_device *, libusb_device_handle **);
    void (*close)(libusb_device_handle *);
    int (*kernel_driver_active)(libusb_device_handle *, int);
    int (*detach_kernel_driver)(libusb_device_handle *, int);
    int (*attach_kernel_driver)(libusb_device_handle *, int);
    int (*claim_interface)(libusb_device_handle *, int);
    int (*release_interface)(libusb_device_handle *, int);
    int (*interrupt_transfer)(libusb_device_handle *, unsigned char, unsigned char *, int, int *, unsigned int);
    const char *(*error_name)(int);
} U;

static libusb_context *s_ctx;
static pthread_t s_thread;
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static volatile bool s_run;
static GcaPort s_port[4];          /* the latest report, under s_lock */
static uint8_t s_rumble_want[4];   /* set by gca_rumble, sent by the thread */

static bool load(void) {
    void *h = dlopen("libusb-1.0.so.0", RTLD_NOW | RTLD_LOCAL);
    if (!h) h = dlopen("libusb-1.0.so", RTLD_NOW | RTLD_LOCAL);
    if (!h) return false;
#define SYM(f) if (!(*(void **)&U.f = dlsym(h, "libusb_" #f))) return false
    SYM(init); SYM(get_device_list); SYM(free_device_list); SYM(get_device_descriptor); SYM(open); SYM(close);
    SYM(kernel_driver_active); SYM(detach_kernel_driver); SYM(attach_kernel_driver); SYM(claim_interface);
    SYM(release_interface); SYM(interrupt_transfer); SYM(error_name);
#undef SYM
    return true;
}

/* the adapter when it is plugged in: opened and claimed, or NULL (*why: the last failure, logged once each) */
static libusb_device_handle *open_adapter(int *why, bool *detached) {
    libusb_device **list;
    ssize_t n = U.get_device_list(s_ctx, &list);
    libusb_device_handle *h = NULL;
    int err = 0;
    for (ssize_t i = 0; i < n && !h && !err; i++) {
        usb_desc d;
        if (U.get_device_descriptor(list[i], &d) || d.idVendor != 0x057E || d.idProduct != 0x0337) continue;
        err = U.open(list[i], &h);
        if (err) h = NULL;
    }
    if (n >= 0) U.free_device_list(list, 1);
    if (!h) {
        if (err && err != *why) {
            if (err == E_ACCESS)
                rt_log("pad: GameCube adapter found but Linux doesn't let programs open it: install Dolphin's udev rule "
                       "(see the README, Linux) or the one from Dolphin / Slippi / Melee launchers, then replug it");
            else rt_log("pad: GameCube adapter found but can't be opened: %s", U.error_name(err));
        }
        *why = err;
        return NULL;
    }
    /* the kernel's HID driver holds it (that is SDL's way in); taken over while the game runs */
    *detached = false;
    if (U.kernel_driver_active(h, 0) == 1) *detached = U.detach_kernel_driver(h, 0) == 0;
    err = U.claim_interface(h, 0);
    if (err) {
        if (err != *why) rt_log("pad: GameCube adapter in use by another program (%s)", U.error_name(err));
        *why = err;
        if (*detached) U.attach_kernel_driver(h, 0);
        U.close(h);
        return NULL;
    }
    *why = 0;
    return h;
}

static void sleep_ms(int ms) {
    struct timespec t = {ms / 1000, (ms % 1000) * 1000000L};
    nanosleep(&t, NULL);
}

static void *reader(void *arg) {
    (void)arg;
    int why = 0;
    while (s_run) {
        bool detached;
        libusb_device_handle *h = open_adapter(&why, &detached);
        if (!h) { for (int i = 0; i < 20 && s_run; i++) sleep_ms(100); continue; } /* plugged in later: looked for every 2 s */
        rt_log("pad: GameCube adapter opened (read directly over USB)");
        unsigned char cmd[5] = {0x13}, rep[37];
        int len, err = U.interrupt_transfer(h, 0x02, cmd, 1, &len, 100); /* start sending reports */
        uint8_t rumble[4] = {0};
        unsigned bad = 0;
        while (s_run && err != E_NO_DEVICE) {
            err = U.interrupt_transfer(h, 0x81, rep, sizeof rep, &len, 100);
            if (err == E_TIMEOUT) continue;
            if (err || len < 37 || rep[0] != 0x21) { if (++bad > 50) break; sleep_ms(10); continue; }
            bad = 0;
            pthread_mutex_lock(&s_lock);
            for (int p = 0; p < 4; p++) {
                const uint8_t *r = rep + 1 + 9 * p;
                GcaPort *o = &s_port[p];
                bool on = (r[0] >> 4) == 1 || (r[0] >> 4) == 2; /* wired / wireless (WaveBird) */
                if (on && !o->on) o->ox = r[3], o->oy = r[4], o->ocx = r[5], o->ocy = r[6]; /* rest position */
                o->on = on;
                o->buttons = (uint16_t)(r[1] | r[2] << 8);
                o->x = r[3], o->y = r[4], o->cx = r[5], o->cy = r[6], o->l = r[7], o->r = r[8];
            }
            uint8_t want[4];
            memcpy(want, s_rumble_want, 4);
            pthread_mutex_unlock(&s_lock);
            if (memcmp(want, rumble, 4)) {
                memcpy(rumble, want, 4);
                cmd[0] = 0x11, memcpy(cmd + 1, rumble, 4);
                U.interrupt_transfer(h, 0x02, cmd, 5, &len, 16);
            }
        }
        if (rumble[0] | rumble[1] | rumble[2] | rumble[3]) {
            memset(cmd, 0, sizeof cmd), cmd[0] = 0x11;
            U.interrupt_transfer(h, 0x02, cmd, 5, &len, 16);
        }
        pthread_mutex_lock(&s_lock);
        memset(s_port, 0, sizeof s_port);
        pthread_mutex_unlock(&s_lock);
        U.release_interface(h, 0);
        if (detached) U.attach_kernel_driver(h, 0);
        U.close(h);
        if (s_run) rt_log("pad: GameCube adapter unplugged");
    }
    return NULL;
}

bool gca_start(void) {
    if (s_run) return true;
    if (!load()) { rt_log("pad: libusb-1.0 not found: the GameCube adapter is left to SDL"); return false; }
    if (U.init(&s_ctx)) return false;
    s_run = true;
    if (pthread_create(&s_thread, NULL, reader, NULL)) { s_run = false; return false; }
    return true;
}

bool gca_port(int port, GcaPort *out) {
    if (!s_run || port < 0 || port > 3) return false;
    pthread_mutex_lock(&s_lock);
    *out = s_port[port];
    pthread_mutex_unlock(&s_lock);
    return out->on;
}

void gca_rumble(int port, bool on) {
    if (port < 0 || port > 3) return;
    pthread_mutex_lock(&s_lock);
    s_rumble_want[port] = on;
    pthread_mutex_unlock(&s_lock);
}

void gca_stop(void) {
    if (!s_run) return;
    s_run = false;
    pthread_join(s_thread, NULL); /* the reader wakes within 100 ms (its transfer timeout) */
}
