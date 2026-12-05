// SPDX-License-Identifier: MPL-2.0
/* A libusbdi for desktop tests of capability `accessory`
 * (NBT_TEST_USBDI_LIBRARY, built on tests/fake_usb): a phone that answers the
 * AOA questions and comes back as an accessory (18d1:2d01, with an adb
 * interface), a USB stick that must never be asked, and a device that never
 * answers. The accessory echoes each bulk-out transfer as "echo:" + data on
 * its bulk-in endpoint; "unplug" unplugs it. NBT_FAKE_USBDI_LOG gets a line
 * per AOA string, start, zero-length transfer, reset and stick question. */
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/usbdi.h>
#include <time.h>
#include <unistd.h>

#include <deque>
#include <string>
#include <vector>

namespace {

enum { kPhone, kStick, kSilent, kAccessory, kDevices };
struct Fake {
    usbd_device_instance_t instance;
    bool plugged;
};
Fake devices[kDevices];
usbd_device handles[kDevices];
usbd_connection connection;
usbd_funcs_t *funcs;
// Pipes: control per device, then the accessory's endpoints 0x81, 0x02, 0x83, 0x04.
usbd_pipe controls[kDevices], bulkIn, bulkOut, adbIn, adbOut;
usbd_desc_node interfaces[2];
usbd_device_descriptor_t deviceDescriptor = {18, 1, 0x18d1, 0x2d01, 1};
int muxConfig = 1, currentConfig = 1; // NBT_FAKE_APPLE_MODE=config3: the mux interface only there
usbd_interface_descriptor_t ifaceDescriptors[2] = {{9, 4, 0, 0, 2, 0xff, 0xff, 0, 0},
                                                   {9, 4, 1, 0, 2, 0xff, 0x42, 1, 0}};
usbd_descriptors_t endpoints[2][2];

struct Pending {
    usbd_urb *urb;
    usbd_pipe *pipe;
    void (*done)(usbd_urb *, usbd_pipe *, void *);
    void *handle;
};
pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
pthread_t worker;
bool running;
std::deque<Pending> reads, completions;
std::deque<std::string> echoes;
std::deque<int> events; // +n: insert device n, -n-1: remove device n

void note(const char *text) {
    const char *path = getenv("NBT_FAKE_USBDI_LOG");
    FILE *f = path ? fopen(path, "a") : NULL;
    if (f) {
        fprintf(f, "%s\n", text);
        fclose(f);
    }
}

int indexOf(usbd_device *d) {
    return d >= handles && d < handles + kDevices ? static_cast<int>(d - handles) : -1;
}

/* With `mutex` held: fail the reads queued on `pipe` (status). */
void failReads(usbd_pipe *pipe, uint32_t status) {
    for (size_t i = reads.size(); i-- > 0;) {
        if (!pipe || reads[i].pipe == pipe) {
            reads[i].urb->status = status;
            reads[i].urb->length = 0;
            completions.push_back(reads[i]);
            reads.erase(reads.begin() + static_cast<long>(i));
        }
    }
}

void *work(void *) {
    pthread_mutex_lock(&mutex);
    while (running) {
        while (!echoes.empty() && !reads.empty()) {
            Pending p = reads.front();
            reads.pop_front();
            const std::string &e = echoes.front();
            const size_t n = e.size() < p.urb->length ? e.size() : p.urb->length;
            memcpy(p.urb->data, e.data(), n);
            p.urb->length = static_cast<uint32_t>(n);
            p.urb->status = USBD_STATUS_CMP;
            echoes.pop_front();
            completions.push_back(p);
        }
        if (!completions.empty()) {
            Pending p = completions.front();
            completions.pop_front();
            pthread_mutex_unlock(&mutex);
            p.done(p.urb, p.pipe, p.handle);
            pthread_mutex_lock(&mutex);
            continue;
        }
        if (!events.empty()) {
            const int e = events.front();
            events.pop_front();
            const int n = e >= 0 ? e : -e - 1;
            devices[n].plugged = e >= 0;
            if (e < 0 && n == kAccessory) {
                echoes.clear();
                failReads(NULL, 0x02000000u);
            }
            usbd_device_instance_t instance = devices[n].instance;
            pthread_mutex_unlock(&mutex);
            (e >= 0 ? funcs->insertion : funcs->removal)(&connection, &instance);
            pthread_mutex_lock(&mutex);
            continue;
        }
        pthread_cond_wait(&wake, &mutex);
    }
    pthread_mutex_unlock(&mutex);
    return NULL;
}

void post(int event) {
    pthread_mutex_lock(&mutex);
    events.push_back(event);
    pthread_cond_signal(&wake);
    pthread_mutex_unlock(&mutex);
}

void setup() {
    const uint32_t ids[kDevices][3] = {
        {0x2717, 0xff48, 0}, {0x0781, 0x5567, 8}, {0x1234, 0x0001, 0xff}, {0x18d1, 0x2d01, 0}};
    for (int i = 0; i < kDevices; ++i) {
        memset(&devices[i], 0, sizeof(devices[i]));
        devices[i].instance.path = 1;
        devices[i].instance.devno = static_cast<uint8_t>(2 + i);
        devices[i].instance.generation = 1;
        devices[i].instance.ident.vendor = ids[i][0];
        devices[i].instance.ident.device = ids[i][1];
        devices[i].instance.ident.dclass = ids[i][2];
        devices[i].instance.config = 1;
        devices[i].plugged = i != kAccessory;
    }
    if (getenv("NBT_FAKE_USBDI_PREATTACHED")) {
        devices[kPhone].plugged = false;
        devices[kAccessory].plugged = true;
    }
    const char *apple = getenv("NBT_FAKE_APPLE_MODE");
    if (apple) {
        devices[kPhone].plugged = false;
        devices[kAccessory].plugged = true;
        devices[kAccessory].instance.ident.vendor = 0x05ac;
        devices[kAccessory].instance.ident.device = 0x12a8;
        devices[kAccessory].instance.config = !strcmp(apple, "unconfigured") ? 0 : 1;
        ifaceDescriptors[0].bInterfaceSubClass = 0xfe;
        ifaceDescriptors[0].bInterfaceProtocol = !strcmp(apple, "other") ? 3 : 2;
        muxConfig = !strcmp(apple, "config3") ? 3 : 1;
        currentConfig = !strcmp(apple, "unconfigured") ? 0 : 1;
        deviceDescriptor.bNumConfigurations = 4;
    }
    const uint8_t addresses[2][2] = {{0x81, 0x02}, {0x83, 0x04}};
    for (int i = 0; i < 2; ++i) {
        for (int j = 0; j < 2; ++j) {
            usbd_endpoint_descriptor_t &e = endpoints[i][j].endpoint;
            e.bLength = 7;
            e.bDescriptorType = USB_DESC_ENDPOINT;
            e.bEndpointAddress = addresses[i][j];
            e.bmAttributes = USB_ATTRIB_BULK;
            e.wMaxPacketSize = 512;
        }
    }
}

} // namespace

extern "C" {

int usbd_connect(usbd_connect_parm_t *p, usbd_connection **out) {
    if (getenv("NBT_FAKE_USBDI_TRACE_CONNECT")) {
        note("CONNECT");
    }
    const char *delay = getenv("NBT_FAKE_USBDI_CONNECT_DELAY_MS");
    if (delay) {
        usleep(static_cast<useconds_t>(strtoul(delay, NULL, 10) % 5000) * 1000);
    }
    if (getenv("NBT_FAKE_USBDI_CONNECT_FAIL")) {
        return EIO;
    }
    setup();
    funcs = p->funcs;
    *out = &connection;
    running = true;
    pthread_create(&worker, NULL, &work, NULL);
    for (int i = 0; i < kDevices; ++i) {
        if (devices[i].plugged) {
            funcs->insertion(&connection, &devices[i].instance);
        }
    }
    return 0;
}

int usbd_disconnect(usbd_connection *) {
    pthread_mutex_lock(&mutex);
    running = false;
    pthread_cond_signal(&wake);
    pthread_mutex_unlock(&mutex);
    pthread_join(worker, NULL);
    return 0;
}

int usbd_attach(usbd_connection *, usbd_device_instance_t *i, size_t, usbd_device **out) {
    for (int n = 0; n < kDevices; ++n) {
        if (devices[n].plugged && devices[n].instance.devno == i->devno &&
            devices[n].instance.generation == i->generation) {
            *out = &handles[n];
            return 0;
        }
    }
    return ENODEV;
}

int usbd_detach(usbd_device *) {
    return 0;
}

usbd_device_descriptor_t *usbd_device_descriptor(usbd_device *, usbd_desc_node **) {
    return &deviceDescriptor;
}

usbd_interface_descriptor_t *usbd_interface_descriptor(usbd_device *d, uint8_t config,
                                                       uint8_t iface, uint8_t,
                                                       usbd_desc_node **node) {
    if (indexOf(d) != kAccessory || iface > 1 ||
        (getenv("NBT_FAKE_APPLE_MODE") && config != muxConfig)) {
        return NULL;
    }
    if (node) {
        *node = &interfaces[iface];
    }
    return &ifaceDescriptors[iface];
}

usbd_descriptors_t *usbd_parse_descriptors(usbd_device *d, usbd_desc_node *root, uint8_t type,
                                           int i, usbd_desc_node **) {
    if (type == USB_DESC_DEVICE) {
        if (indexOf(d) == kStick) {
            note("ASKED the stick");
        }
        return reinterpret_cast<usbd_descriptors_t *>(&deviceDescriptor);
    }
    if (type == USB_DESC_ENDPOINT && root >= interfaces && root < interfaces + 2 && i < 2) {
        return &endpoints[root - interfaces][i];
    }
    return NULL;
}

usbd_endpoint_descriptor_t *usbd_endpoint_descriptor(usbd_device *, uint8_t, uint8_t iface, uint8_t,
                                                     uint8_t address, usbd_desc_node **) {
    for (int j = 0; iface < 2 && j < 2; ++j) {
        if (endpoints[iface][j].endpoint.bEndpointAddress == address) {
            return &endpoints[iface][j].endpoint;
        }
    }
    return NULL;
}

int usbd_open_pipe(usbd_device *d, usbd_descriptors_t *descriptor, usbd_pipe **out) {
    if (descriptor == reinterpret_cast<usbd_descriptors_t *>(&deviceDescriptor)) {
        *out = &controls[indexOf(d)];
        return 0;
    }
    const char *apple = getenv("NBT_FAKE_APPLE_MODE");
    if (apple && indexOf(d) == kAccessory &&
        (!strcmp(apple, "busy") || currentConfig != muxConfig)) {
        return EBUSY;
    }
    usbd_pipe *const pipes[2][2] = {{&bulkIn, &bulkOut}, {&adbIn, &adbOut}};
    for (int i = 0; i < 2; ++i) {
        for (int j = 0; j < 2; ++j) {
            if (descriptor == &endpoints[i][j]) {
                *out = pipes[i][j];
                return 0;
            }
        }
    }
    return EINVAL;
}

int usbd_abort_pipe(usbd_pipe *pipe) {
    pthread_mutex_lock(&mutex);
    failReads(pipe, USBD_STATUS_ABORTED);
    pthread_cond_signal(&wake);
    pthread_mutex_unlock(&mutex);
    return 0;
}

int usbd_close_pipe(usbd_pipe *) {
    return 0;
}

usbd_urb *usbd_alloc_urb(usbd_urb *) {
    return static_cast<usbd_urb *>(calloc(1, sizeof(usbd_urb)));
}

void usbd_free_urb(usbd_urb *u) {
    free(u);
}

void *usbd_alloc(size_t n) {
    return malloc(n);
}

void usbd_free(void *p) {
    free(p);
}

int usbd_setup_interrupt(usbd_urb *, uint32_t, void *, uint32_t) {
    return EINVAL;
}

int usbd_setup_vendor(usbd_urb *u, uint32_t, uint16_t request, uint16_t type, uint16_t,
                      uint16_t index, void *data, uint32_t length) {
    u->request = request;
    u->type = type;
    u->index = index;
    u->data = data;
    u->length = length;
    return 0;
}

int usbd_setup_bulk(usbd_urb *u, uint32_t flags, void *data, uint32_t length) {
    u->type = static_cast<uint16_t>(flags);
    u->data = data;
    u->length = length;
    return 0;
}

int usbd_io(usbd_urb *u, usbd_pipe *pipe, void (*done)(usbd_urb *, usbd_pipe *, void *),
            void *handle, uint32_t) {
    if (pipe >= controls && pipe < controls + kDevices) {
        const int n = static_cast<int>(pipe - controls);
        if (getenv("NBT_FAKE_APPLE_MODE") && n == kAccessory) {
            note("APPLE CONTROL");
        }
        if (n == kSilent) {
            u->status = USBD_STATUS_TIMEOUT;
            return ETIMEDOUT;
        }
        u->status = USBD_STATUS_CMP;
        if (u->request == 51) {
            static_cast<uint8_t *>(u->data)[0] = 2;
            static_cast<uint8_t *>(u->data)[1] = 0;
            u->length = 2;
        } else if (u->request == 52) {
            char line[200];
            snprintf(line, sizeof(line), "STRING %u %s", u->index, static_cast<char *>(u->data));
            note(line);
        } else if (u->request == 53) {
            note("START");
            post(-kPhone - 1);
            post(kAccessory);
        }
        return 0;
    }
    pthread_mutex_lock(&mutex);
    Pending p = {u, pipe, done, handle};
    if (pipe == &bulkIn) {
        if (getenv("NBT_FAKE_USBDI_READ_FAIL")) {
            note("READ FAIL");
            u->status = USBD_STATUS_ABORTED;
            u->length = 0;
            completions.push_back(p);
        } else {
            reads.push_back(p);
        }
    } else if (pipe == &bulkOut) {
        const std::string data(static_cast<char *>(u->data), u->length);
        if (!u->length) {
            note("ZLP");
        } else if (data == "unplug") {
            events.push_back(-kAccessory - 1);
        } else {
            echoes.push_back("echo:" + data);
        }
        u->status = USBD_STATUS_CMP;
        completions.push_back(p);
    } else {
        pthread_mutex_unlock(&mutex);
        return EINVAL;
    }
    pthread_cond_signal(&wake);
    pthread_mutex_unlock(&mutex);
    return 0;
}

int usbd_urb_status(usbd_urb *u, uint32_t *status, uint32_t *length) {
    *status = u->status;
    *length = u->length;
    return 0;
}

int usbd_select_config(usbd_device *, uint8_t config) {
    if (getenv("NBT_FAKE_APPLE_MODE")) {
        char text[16];
        snprintf(text, sizeof(text), "CONFIG %u", static_cast<unsigned>(config));
        note(text);
        currentConfig = config;
    }
    return 0;
}

int usbd_select_interface(usbd_device *, uint8_t, uint8_t) {
    if (getenv("NBT_FAKE_APPLE_MODE")) {
        note("INTERFACE");
    }
    return 0;
}

int usbd_reset_device(usbd_device *d) {
    if (indexOf(d) != kAccessory) {
        return EINVAL;
    }
    note("RESET");
    pthread_mutex_lock(&mutex);
    events.push_back(-kAccessory - 1);
    pthread_mutex_unlock(&mutex);
    // It comes back as a new device generation.
    pthread_mutex_lock(&mutex);
    while (!events.empty()) {
        pthread_cond_signal(&wake);
        pthread_mutex_unlock(&mutex);
        struct timespec pause = {0, 2000000};
        nanosleep(&pause, NULL);
        pthread_mutex_lock(&mutex);
    }
    devices[kAccessory].instance.generation = 2;
    events.push_back(getenv("NBT_FAKE_RESET_TO_PHONE") ? kPhone : kAccessory);
    pthread_cond_signal(&wake);
    pthread_mutex_unlock(&mutex);
    return 0;
}

} // extern "C"
