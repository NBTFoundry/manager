// SPDX-License-Identifier: MPL-2.0
#include "nbt/qnx_screen.h"
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MAX_SLOTS 4

typedef struct {
    int used;
    int has_window;
    int has_buffer;
    int has_buffer2; /* the second buffer's handle */
    int buffers;
    int front; /* the buffer posted last */
    int visible;
    int posted;
    int width;
    int height;
    int format;
    char id[33];
    unsigned char pixels[2][1440 * 540 * 4];
} FakeScreenSlot;

static FakeScreenSlot slots[MAX_SLOTS];

static void trace(const char *event) {
    const char *path = getenv("NBT_FAKE_SCREEN_LOG");
    FILE *file;
    if (!path || !(file = fopen(path, "a"))) {
        return;
    }
    fprintf(file, "%s\n", event);
    fclose(file);
}

/* A call that does not come back, once: NBT_FAKE_SCREEN_STALL names a file holding
 * "post 4.0" or "destroy 4.0" (the call and its seconds), taken by the call. A
 * signal does not end it, as in a server that is not answering. */
static void stall(const char *call) {
    const char *path = getenv("NBT_FAKE_SCREEN_STALL");
    FILE *file;
    char name[16];
    double seconds = 0;
    int fields;
    struct timespec left;
    if (!path || !(file = fopen(path, "r"))) {
        return;
    }
    fields = fscanf(file, "%15s %lf", name, &seconds);
    fclose(file);
    if (fields != 2 || strcmp(name, call) || remove(path)) {
        return;
    }
    left.tv_sec = (time_t)seconds;
    left.tv_nsec = (long)((seconds - (double)left.tv_sec) * 1e9);
    while (nanosleep(&left, &left) && errno == EINTR) {
    }
}

static FakeScreenSlot *slotFromContext(nbt_screen_context c) {
    for (int i = 0; i < MAX_SLOTS; ++i) {
        if (slots[i].used && c == (nbt_screen_context)&slots[i].used) {
            return &slots[i];
        }
    }
    return NULL;
}

static FakeScreenSlot *slotFromWindow(nbt_screen_window w) {
    for (int i = 0; i < MAX_SLOTS; ++i) {
        if (slots[i].used && slots[i].has_window && w == (nbt_screen_window)&slots[i].has_window) {
            return &slots[i];
        }
    }
    return NULL;
}

/* The slot of a buffer handle, and which of its buffers it is. */
static FakeScreenSlot *slotFromBuffer(nbt_screen_buffer b, int *index) {
    for (int i = 0; i < MAX_SLOTS; ++i) {
        if (!slots[i].used || !slots[i].has_buffer) {
            continue;
        }
        if (b == (nbt_screen_buffer)&slots[i].has_buffer) {
            *index = 0;
            return &slots[i];
        }
        if (slots[i].buffers == 2 && b == (nbt_screen_buffer)&slots[i].has_buffer2) {
            *index = 1;
            return &slots[i];
        }
    }
    return NULL;
}

static nbt_screen_buffer bufferHandle(FakeScreenSlot *s, int index) {
    return index ? (nbt_screen_buffer)&s->has_buffer2 : (nbt_screen_buffer)&s->has_buffer;
}

int screen_create_context(nbt_screen_context *p, int flags) {
    if (!p || flags != NBT_SCREEN_APPLICATION_CONTEXT) {
        return -1;
    }
    for (int i = 0; i < MAX_SLOTS; ++i) {
        if (!slots[i].used) {
            memset(&slots[i], 0, sizeof(slots[i]));
            slots[i].used = 1;
            slots[i].width = 640;
            slots[i].height = 240;
            *p = (nbt_screen_context)&slots[i].used;
            return 0;
        }
    }
    return -1;
}

int screen_destroy_context(nbt_screen_context p) {
    FakeScreenSlot *s = slotFromContext(p);
    trace("destroy-context");
    if (!s) {
        return -1;
    }
    s->used = 0;
    if (getenv("NBT_FAKE_SCREEN_BUSY")) {
        errno = EIO; /* cleanup can change errno */
    }
    return 0;
}

int screen_create_window(nbt_screen_window *p, nbt_screen_context c) {
    FakeScreenSlot *s = slotFromContext(c);
    if (!p || !s || s->has_window) {
        return -1;
    }
    const char *busy = getenv("NBT_FAKE_SCREEN_BUSY");
    static int refused;
    if (busy && (!refused || !strcmp(busy, "always"))) {
        refused = 1;
        trace("window-busy");
        errno = EBUSY;
        return -1;
    }
    s->has_window = 1;
    *p = (nbt_screen_window)&s->has_window;
    return 0;
}

int screen_destroy_window(nbt_screen_window p) {
    FakeScreenSlot *s = slotFromWindow(p);
    stall("destroy");
    trace("destroy-window");
    if (!s) {
        return -1;
    }
    s->has_window = 0;
    s->has_buffer = 0;
    s->buffers = 0;
    return 0;
}

int screen_set_window_property_iv(nbt_screen_window w, int prop, const int *value) {
    FakeScreenSlot *s = slotFromWindow(w);
    if (!s || !value) {
        return -1;
    }
    if (prop == NBT_SCREEN_PROPERTY_FORMAT) {
        s->format = *value;
    } else if (prop == NBT_SCREEN_PROPERTY_BUFFER_SIZE) {
        char event[64];
        if (value[0] <= 0 || value[1] <= 0 ||
            (size_t)value[0] * (size_t)value[1] * 4 > sizeof(s->pixels[0])) {
            return -1;
        }
        s->width = value[0];
        s->height = value[1];
        snprintf(event, sizeof(event), "size %dx%d", s->width, s->height);
        trace(event);
    } else if (prop == NBT_SCREEN_PROPERTY_VISIBLE) {
        if (*value && !s->posted) {
            return -1;
        }
        s->visible = *value;
        trace(s->visible ? "show" : "hide");
    }
    return 0;
}

int screen_set_window_property_cv(nbt_screen_window w, int prop, int length, const char *value) {
    FakeScreenSlot *s = slotFromWindow(w);
    char event[64];
    if (!s || prop != NBT_SCREEN_PROPERTY_ID_STRING || !value || length <= 0 || length > 32) {
        return -1;
    }
    memcpy(s->id, value, (size_t)length);
    s->id[length] = '\0';
    snprintf(event, sizeof(event), "id %.*s", length, value);
    trace(event);
    return 0;
}

int screen_create_window_buffers(nbt_screen_window w, int n) {
    FakeScreenSlot *s = slotFromWindow(w);
    if (!s || n < 1 || n > 2 || (n == 2 && getenv("NBT_FAKE_SCREEN_ONE_BUFFER"))) {
        return -1;
    }
    s->has_buffer = 1;
    s->buffers = n;
    s->front = n - 1; /* the first render buffer is buffer 0 */
    return 0;
}

int screen_get_window_property_pv(nbt_screen_window w, int prop, void **value) {
    FakeScreenSlot *s = slotFromWindow(w);
    if (!s || !s->has_buffer || prop != NBT_SCREEN_PROPERTY_RENDER_BUFFERS || !value) {
        return -1;
    }
    /* The one not shown first: after a post, Screen keeps the posted one. */
    value[0] = bufferHandle(s, s->buffers == 2 ? !s->front : 0);
    if (s->buffers == 2) {
        value[1] = bufferHandle(s, s->front);
    }
    return 0;
}

int screen_get_buffer_property_pv(nbt_screen_buffer b, int prop, void **value) {
    int index = 0;
    FakeScreenSlot *s = slotFromBuffer(b, &index);
    if (!s || prop != NBT_SCREEN_PROPERTY_POINTER || !value) {
        return -1;
    }
    *value = s->pixels[index];
    return 0;
}

int screen_get_buffer_property_iv(nbt_screen_buffer b, int prop, int *value) {
    int index = 0;
    FakeScreenSlot *s = slotFromBuffer(b, &index);
    if (!s || !value) {
        return -1;
    }
    if (prop == NBT_SCREEN_PROPERTY_STRIDE) {
        *value = s->width * 4;
    } else if (prop == NBT_SCREEN_PROPERTY_SIZE) {
        *value = s->width * s->height * 4;
    } else {
        return -1;
    }
    return 0;
}

static int has_nonzero_pixel(const unsigned char *pixels, int width, int height) {
    const size_t total = (size_t)width * (size_t)height * 4u;
    for (size_t i = 0; i < total; i += 4) {
        if (pixels[i] || pixels[i + 1] || pixels[i + 2] || pixels[i + 3]) {
            return 1;
        }
    }
    return 0;
}

int screen_post_window(nbt_screen_window w, nbt_screen_buffer b, int n, const int *r, int flags) {
    FakeScreenSlot *s = slotFromWindow(w);
    int index = 0;
    unsigned char *pixels;
    if (!s || slotFromBuffer(b, &index) != s || n != 1 || !r || flags != 0 || r[0] < 0 ||
        r[1] < 0 || r[2] <= 0 || r[3] <= 0 || r[0] + r[2] > s->width || r[1] + r[3] > s->height) {
        return -1;
    }
    stall("post");
    pixels = s->pixels[index];
    s->front = index;
    s->posted = 1;
    {
        /* What Screen would show: the posted buffer, whole. */
        const char *path = getenv("NBT_FAKE_SCREEN_DUMP");
        FILE *file;
        if (path && (file = fopen(path, "wb")) != NULL) {
            fwrite(pixels, 4, (size_t)s->width * (size_t)s->height, file);
            fclose(file);
        }
    }
    trace("post");
    if (s->format == NBT_SCREEN_FORMAT_RGBA8888 && s->id[0]) {
        const char *vpath = getenv("NBT_FAKE_VOLUME_SCREEN_LOG");
        FILE *vfile;
        if (vpath && (vfile = fopen(vpath, "a")) != NULL) {
            fprintf(vfile, "%s %s\n", s->id,
                    has_nonzero_pixel(pixels, s->width, s->height) ? "drawn" : "clear");
            fclose(vfile);
        }
    }
    {
        const char *path = getenv("NBT_FAKE_SCREEN_TIME_LOG");
        struct timespec now;
        FILE *file;
        if (path && !clock_gettime(CLOCK_MONOTONIC, &now) && (file = fopen(path, "a")) != NULL) {
            fprintf(file, "%ld.%03ld\n", (long)now.tv_sec, now.tv_nsec / 1000000L);
            fclose(file);
        }
    }
    {
        const char *path = getenv("NBT_FAKE_SCREEN_COLOR_LOG");
        FILE *file;
        uint32_t color;
        memcpy(&color, pixels, sizeof(color));
        if (path && (file = fopen(path, "a")) != NULL) {
            fprintf(file, "%08x\n", (unsigned)color);
            fclose(file);
        }
    }
    return 0;
}
