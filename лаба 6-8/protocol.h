#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stdint.h>
#include <zmq.h>

#define MAX_LENGTH 100000000
#define CHUNK_SIZE 65536
#define TIMEOUT_MS 2000

// Оба процесса запускаются на одной машине и используют общий формат заголовка.
typedef enum { READY, EXEC, PART, DONE, FAILED, PING, PONG, STOP } Operation;

typedef struct {
    uint64_t tag;
    uint64_t operation;
} Header;

static inline void *open_socket(void *context) {
    void *socket = zmq_socket(context, ZMQ_DEALER);
    if (!socket) return NULL;
    int zero = 0, timeout = TIMEOUT_MS, limit = 8;
    int64_t max_size = MAX_LENGTH;
    if (zmq_setsockopt(socket, ZMQ_LINGER, &zero, sizeof zero) ||
        zmq_setsockopt(socket, ZMQ_SNDTIMEO, &timeout, sizeof timeout) ||
        zmq_setsockopt(socket, ZMQ_RCVTIMEO, &timeout, sizeof timeout) ||
        zmq_setsockopt(socket, ZMQ_SNDHWM, &limit, sizeof limit) ||
        zmq_setsockopt(socket, ZMQ_RCVHWM, &limit, sizeof limit) ||
        zmq_setsockopt(socket, ZMQ_MAXMSGSIZE, &max_size, sizeof max_size)) {
        zmq_close(socket);
        return NULL;
    }
    return socket;
}

static inline int send_header(void *socket, Operation op, uint64_t tag) {
    Header header = {tag, op};
    int flags = (op == EXEC || op == PART) ? ZMQ_SNDMORE : 0;
    return zmq_send(socket, &header, sizeof header, flags);
}

#endif
