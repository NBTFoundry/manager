// SPDX-License-Identifier: MPL-2.0
/* Host stand-in for libsys_dsi_colibry with several clients in one process
 * (capability `dsi`, src/process/dsi_service.cpp): each client attaches when
 * its connection starts; a request is answered on that connection with id
 * 0x80000000 + request, type 0x101 and the request's bytes; a notification
 * request with a message of that id, type 0x102 and "inform"; request 0xdead
 * detaches the client and attaches it again. Calls are logged to
 * NBT_FAKE_DSI_SERVICES_LOG as "CLIENT <role>.<interface> <major>.<minor>",
 * "REQUEST <name> <id> <hex>" and "NOTIFY <name> <id>". */
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CLIENT_PARTY 0x110
#define SERVER_PARTY 0x118
#define CLIENT_CHANNEL 0x130
#define CLIENT_SOCKET 0x138
#define CLIENT_IPC_FD 0x140
#define CLIENTS 16
#define QUEUED 32

void *_ZTV10CDSIClient[2 + 8];

struct message {
    uint32_t type, id, length;
    unsigned char data[256];
};

struct client {
    unsigned char *object;
    void *connection;
    char name[96];
    struct message queue[QUEUED];
    unsigned queued;
    uint32_t sequence;
};

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static struct client clients[CLIENTS];
static unsigned client_count;
/* The request being built: one at a time, from ctor to dtor. */
static pthread_mutex_t stream_lock = PTHREAD_MUTEX_INITIALIZER;
static struct client *stream_client;
static unsigned stream_id;
static unsigned char stream_data[256];
static size_t stream_length;

static void note(const char *line) {
    const char *path = getenv("NBT_FAKE_DSI_SERVICES_LOG");
    FILE *log = path ? fopen(path, "a") : NULL;
    if (log) {
        fprintf(log, "%s\n", line);
        fclose(log);
    }
}

static void pause_ms(long ms) {
    struct timespec t = {ms / 1000, (ms % 1000) * 1000000L};
    nanosleep(&t, NULL);
}

static struct client *by_object(const void *object) {
    for (unsigned i = 0; i < client_count; ++i) {
        if (clients[i].object == object) {
            return &clients[i];
        }
    }
    return NULL;
}

static void queue(struct client *c, uint32_t type, uint32_t id, const unsigned char *data,
                  size_t length) {
    if (c->queued < QUEUED && length <= sizeof(c->queue[0].data)) {
        struct message *m = &c->queue[c->queued++];
        m->type = type;
        m->id = id;
        m->length = (uint32_t)length;
        if (length) {
            memcpy(m->data, data, length);
        }
    }
}

void _ZN14CDSIConnectionC1Ev(void *connection) {
    (void)connection;
}

int _ZN14CDSIConnection3addER10CDSIClient(void *connection, void *object) {
    pthread_mutex_lock(&lock);
    struct client *c = by_object(object);
    if (c) {
        c->connection = connection;
    }
    pthread_mutex_unlock(&lock);
    return 1;
}

void _ZN10CDSIClientC1EPKcS1_ii(void *object, const char *interface, const char *role, int major,
                                int minor) {
    char line[160];
    void **vptr = _ZTV10CDSIClient + 2;
    const int fd = 42;
    memcpy(object, &vptr, sizeof(vptr));
    memcpy((unsigned char *)object + CLIENT_IPC_FD, &fd, sizeof(fd));
    pthread_mutex_lock(&lock);
    if (client_count < CLIENTS) {
        struct client *c = &clients[client_count++];
        memset(c, 0, sizeof(*c));
        c->object = object;
        snprintf(c->name, sizeof(c->name), "%s.%s", role, interface);
    }
    pthread_mutex_unlock(&lock);
    snprintf(line, sizeof(line), "CLIENT %s.%s %d.%d", role, interface, major, minor);
    note(line);
}

void _ZN10CDSIClient15setNotificationEj(void *object, unsigned attribute) {
    char line[160];
    static const unsigned char inform[] = "inform";
    pthread_mutex_lock(&lock);
    struct client *c = by_object(object);
    if (c) {
        snprintf(line, sizeof(line), "NOTIFY %s %x", c->name, attribute);
        queue(c, 0x102, attribute, inform, sizeof(inform) - 1);
    }
    pthread_mutex_unlock(&lock);
    if (c) {
        note(line);
    }
}

void _ZN11CDSIOStreamC1ER11CDSIChannelP13CDSITCPSocketiN3DSI11RequestTypeENS4_7CommandEjRK8SPartyIDS9_i(
    void *stream, void *channel, void *socket, int fd, unsigned type, unsigned command, unsigned id,
    const void *from, const void *to, int flags) {
    unsigned char *object = (unsigned char *)channel - CLIENT_CHANNEL;
    (void)stream;
    pthread_mutex_lock(&stream_lock);
    pthread_mutex_lock(&lock);
    stream_client = by_object(object);
    pthread_mutex_unlock(&lock);
    if (socket != object + CLIENT_SOCKET || fd != 42 || type != 0x100 || command != 7 ||
        from != object + CLIENT_PARTY || to != object + SERVER_PARTY || flags) {
        stream_client = NULL;
    }
    stream_id = id;
    stream_length = 0;
}

void _ZN11CDSIOStream5writeEPKvj(void *stream, const void *data, unsigned length) {
    (void)stream;
    if (length <= sizeof(stream_data) - stream_length) {
        memcpy(stream_data + stream_length, data, length);
        stream_length += length;
    }
}

int _ZN11CDSIOStream4sendEi(void *stream, int timeout) {
    char line[160 + 2 * sizeof(stream_data)];
    int n;
    (void)stream;
    (void)timeout;
    if (!stream_client) {
        note("REQUEST-BAD");
        return -1;
    }
    n = snprintf(line, sizeof(line), "REQUEST %s %x ", stream_client->name, stream_id);
    for (size_t i = 0; i < stream_length; ++i) {
        n += snprintf(line + n, sizeof(line) - (size_t)n, "%02x", stream_data[i]);
    }
    note(line);
    pthread_mutex_lock(&lock);
    if (stream_id == 0xdead) {
        queue(stream_client, 0, 0xdead, NULL, 0); // detach, then attach again
    } else {
        queue(stream_client, 0x101, 0x80000000u + stream_id, stream_data, stream_length);
    }
    pthread_mutex_unlock(&lock);
    return 0;
}

void _ZN11CDSIOStreamD1Ev(void *stream) {
    (void)stream;
    stream_client = NULL;
    pthread_mutex_unlock(&stream_lock);
}

static void call_slot(unsigned char *object, unsigned slot) {
    void (*function)(void *);
    void **vtable;
    memcpy(&vtable, object, sizeof(vtable));
    *(void **)&function = vtable[slot];
    function(object);
}

static void deliver(unsigned char *object, const struct message *m, uint32_t sequence) {
    unsigned char stream[0x60];
    const unsigned char *data = m->data;
    void (*on_data)(void *, void *);
    void **vtable;
    memset(stream, 0, sizeof(stream));
    memcpy(stream + 0x08, &m->length, sizeof(m->length));
    memcpy(stream + 0x10, &data, sizeof(data));
    memcpy(stream + 0x44, &m->type, sizeof(m->type));
    memcpy(stream + 0x48, &m->id, sizeof(m->id));
    memcpy(stream + 0x4c, &sequence, sizeof(sequence));
    memcpy(&vtable, object, sizeof(vtable));
    *(void **)&on_data = vtable[7];
    on_data(object, stream);
}

void _ZN14CDSIConnection5startEv(void *connection) {
    struct client *c = NULL;
    pthread_mutex_lock(&lock);
    for (unsigned i = 0; i < client_count && !c; ++i) {
        c = clients[i].connection == connection ? &clients[i] : NULL;
    }
    pthread_mutex_unlock(&lock);
    if (!c) {
        note("START-BAD");
        return;
    }
    call_slot(c->object, 3);
    for (;;) {
        struct message batch[QUEUED];
        unsigned count;
        pthread_mutex_lock(&lock);
        count = c->queued;
        memcpy(batch, c->queue, count * sizeof(batch[0]));
        c->queued = 0;
        pthread_mutex_unlock(&lock);
        for (unsigned i = 0; i < count; ++i) {
            if (batch[i].id == 0xdead && !batch[i].type) {
                call_slot(c->object, 4);
                call_slot(c->object, 3);
                continue;
            }
            deliver(c->object, &batch[i], ++c->sequence);
        }
        pause_ms(5);
    }
}
