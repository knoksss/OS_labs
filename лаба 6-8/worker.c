#include "protocol.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/prctl.h>
#include <signal.h>
#include <unistd.h>

static int stopping;

// Пока идёт поиск, контроллер может прислать проверку или команду остановки.
static int check_control(void *socket) {
    Header request;
    int n = zmq_recv(socket, &request, sizeof request, ZMQ_DONTWAIT);
    if (n < 0 && errno == EAGAIN) return 0;
    if (n != sizeof request) return -1;
    if (request.operation == STOP) stopping = 1;
    if (request.operation != PING) return -1;
    return send_header(socket, PONG, request.tag);
}

static int send_part(void *socket, uint64_t tag, const char *data, size_t size) {
    if (send_header(socket, PART, tag) < 0) return -1;
    return zmq_send(socket, data, size, 0);
}

// КМП. После совпадения сохраняем подходящий префикс для перекрывающихся вхождений.
static int search(void *socket, uint64_t tag, const char *text, size_t n,
                  const char *pattern, size_t m) {
    if (m == 0) return send_header(socket, FAILED, tag);
    if (m > n) return send_header(socket, DONE, tag);
    uint32_t *prefix = calloc(m, sizeof *prefix);
    if (!prefix) return send_header(socket, FAILED, tag);

    size_t matched = 0;
    unsigned steps = 0;
    for (size_t i = 1; i < m; ++i) {
        while (matched && pattern[i] != pattern[matched]) {
            matched = prefix[matched - 1];
            if (++steps % CHUNK_SIZE == 0 && check_control(socket) < 0) goto interrupted;
        }
        if (pattern[i] == pattern[matched]) ++matched;
        prefix[i] = (uint32_t)matched;
        if (++steps % CHUNK_SIZE == 0 && check_control(socket) < 0) goto interrupted;
    }

    char buffer[CHUNK_SIZE];
    size_t used = 0;
    const char *separator = "";
    matched = 0;
    for (size_t i = 0; i < n; ++i) {
        while (matched && text[i] != pattern[matched]) {
            matched = prefix[matched - 1];
            if (++steps % CHUNK_SIZE == 0 && check_control(socket) < 0) goto interrupted;
        }
        if (text[i] == pattern[matched]) ++matched;
        if (matched == m) {
            // Позиция занимает не более восьми цифр.
            if (sizeof buffer - used < 10) {
                if (send_part(socket, tag, buffer, used) < 0) goto interrupted;
                used = 0;
            }
            used += snprintf(buffer + used, sizeof buffer - used, "%s%zu",
                             separator, i + 1 - m);
            separator = ";";
            matched = prefix[matched - 1];
        }
        if (++steps % CHUNK_SIZE == 0 && check_control(socket) < 0) goto interrupted;
    }
    free(prefix);
    if (used && send_part(socket, tag, buffer, used) < 0) return -1;
    return send_header(socket, DONE, tag);

interrupted:
    free(prefix);
    return -1;
}

static int receive_job(void *socket, uint64_t tag) {
    zmq_msg_t text, pattern;
    zmq_msg_init(&text);
    zmq_msg_init(&pattern);
    int result = -1;
    if (zmq_msg_recv(&text, socket, 0) >= 0 && zmq_msg_more(&text) &&
        zmq_msg_recv(&pattern, socket, 0) >= 0 && !zmq_msg_more(&pattern)) {
        result = search(socket, tag, zmq_msg_data(&text), zmq_msg_size(&text),
                        zmq_msg_data(&pattern), zmq_msg_size(&pattern));
    }
    zmq_msg_close(&pattern);
    zmq_msg_close(&text);
    return result;
}

static int serve(void *socket) {
    if (send_header(socket, READY, 0) < 0) return 1;
    for (;;) {
        Header request;
        int n = zmq_recv(socket, &request, sizeof request, 0);
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) continue;
        if (n != sizeof request) return 1;
        switch (request.operation) {
        case STOP:
            return 0;
        case PING:
            if (send_header(socket, PONG, request.tag) < 0) return 1;
            break;
        case EXEC:
            if (receive_job(socket, request.tag) < 0) return stopping ? 0 : 1;
            break;
        default:
            return 1;
        }
    }
}

int main(int argc, char **argv) {
    if (argc != 2) return 1;
    // Если управляющий процесс аварийно завершится, ОС остановит и работника.
    if (prctl(PR_SET_PDEATHSIG, SIGTERM) < 0 || getppid() == 1) return 1;
    void *context = zmq_ctx_new();
    if (!context) return 1;
    void *socket = open_socket(context);
    int result = 1;
    if (socket && zmq_connect(socket, argv[1]) == 0) result = serve(socket);
    if (socket) zmq_close(socket);
    zmq_ctx_term(context);
    return result;
}
