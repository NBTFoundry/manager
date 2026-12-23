/* SPDX-License-Identifier: MPL-2.0 */
/* vmostd's client library (libvmostclient) as tests/test_vmost.cpp needs it: it keeps what the
 * manager sent and passes on what the test makes the bus say. NBT_FAKE_VMOST_PUSH_MS: the knob is
 * pushed that long after the connection. */
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

struct message {
    uint16_t device;
    uint8_t fblock, inst;
    uint16_t function;
    uint32_t op;
    uint16_t length;
    uint8_t *data;
    uint32_t channel;
};

int connected;
int fake_refuse = 1; /* the daemon is not up at the first try */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static void (*receive)(const struct message *, void *);
static void *receiver;
static char record[4096];

static void note(const char *line) {
    pthread_mutex_lock(&lock);
    if (strlen(record) + strlen(line) < sizeof(record)) {
        strcat(record, line);
    }
    pthread_mutex_unlock(&lock);
}

/* What the manager asked since the last call, a line each. */
void fake_take(char *out, size_t size) {
    pthread_mutex_lock(&lock);
    snprintf(out, size, "%s", record);
    record[0] = 0;
    pthread_mutex_unlock(&lock);
}

void fake_say(const struct message *message) {
    receive(message, receiver);
}

static void *push(void *wait_ms) {
    const long ms = atol(wait_ms);
    const struct timespec wait = {ms / 1000, ms % 1000 * 1000000};
    uint8_t knob[] = {1, 0, 100, 0, 0, 0, 0, 0xFF};
    const struct message report = {0x0101, 0xe5, 3, 0xc46, 12, sizeof(knob), knob, 0};
    nanosleep(&wait, NULL);
    for (int i = 0; i < 3; ++i) {
        knob[3] = i == 1;
        fake_say(&report);
    }
    return NULL;
}

int vmostConnect(void (*received)(const struct message *, void *), void *user, int own_thread) {
    if (connected) {
        return 27;
    }
    if (fake_refuse) {
        fake_refuse = 0;
        note("refused\n");
        return 3;
    }
    receive = received;
    receiver = user;
    note(own_thread ? "connect\n" : "connect without a thread\n");
    connected = 1;
    pthread_t thread;
    char *wait_ms = getenv("NBT_FAKE_VMOST_PUSH_MS");
    if (wait_ms && !pthread_create(&thread, NULL, push, wait_ms)) {
        pthread_detach(thread);
    }
    return 0;
}

int vmostFblockShadowRegister(uint8_t fblock, uint8_t inst) {
    char line[32];
    snprintf(line, sizeof(line), "shadow %02X.%02X\n", fblock, inst);
    note(line);
    return 0;
}

int vmostMostMsgSend(const struct message *message) {
    char line[256];
    int n = snprintf(line, sizeof(line), "send %04X %02X.%02X.%03X.%u", message->device,
                     message->fblock, message->inst, message->function, message->op);
    for (unsigned i = 0; i < message->length && n < 200; ++i) {
        n += snprintf(line + n, sizeof(line) - (size_t)n, " %02X", message->data[i]);
    }
    snprintf(line + n, sizeof(line) - (size_t)n, "\n");
    note(line);
    return 0;
}

int vmostOwnAddrGet(uint16_t *address) {
    *address = 0x0100;
    return 0;
}
