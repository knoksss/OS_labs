#include "input.h"
#include "protocol.h"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

typedef struct Node {
    int id;
    pid_t pid;
    void *socket;
    struct Node *next;
    Command *first, *last;
    uint64_t job_tag, ping_tag;
    int64_t last_activity, ping_deadline;
    FILE *result;
    bool available;
} Node;

static Node *nodes;
static uint64_t sequence;
static void *context;

static int64_t now_ms(void) {
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (int64_t)time.tv_sec * 1000 + time.tv_nsec / 1000000;
}

static bool alive(Node *node) {
    if (node->pid <= 0) return false;
    pid_t pid;
    do {
        pid = waitpid(node->pid, NULL, WNOHANG);
    } while (pid < 0 && errno == EINTR);
    if (pid == 0) return true;
    node->pid = 0;
    return false;
}

static void finish_job(Node *node, const char *error) {
    if (error) {
        printf("Error:%d: %s\n", node->id, error);
    } else if (!node->result) {
        printf("Ok:%d: -1\n", node->id);
    } else if (fseek(node->result, 0, SEEK_SET)) {
        printf("Error:%d: Could not read result\n", node->id);
    } else {
        char buffer[CHUNK_SIZE];
        size_t size;
        printf("Ok:%d: ", node->id);
        while ((size = fread(buffer, 1, sizeof buffer, node->result)) > 0)
            fwrite(buffer, 1, size, stdout);
        putchar('\n');
    }
    if (node->result) fclose(node->result);
    node->result = NULL;
    Command *job = node->first;
    node->first = job->next;
    if (!node->first) node->last = NULL;
    free_command(job);
    node->job_tag = 0;
}

// Сохраняем запись об аварийно завершённом процессе для pingall.
static void disconnect_node(Node *node) {
    node->available = false;
    node->ping_tag = 0;
    while (node->first) finish_job(node, "Node is unavailable");
    if (node->socket) zmq_close(node->socket);
    node->socket = NULL;
    if (alive(node)) {
        kill(node->pid, SIGKILL);
        while (waitpid(node->pid, NULL, 0) < 0 && errno == EINTR) {}
        node->pid = 0;
    }
}

static void create_node(Node **slot, int id) {
    if (id == -1) {
        puts("Error: Node ID -1 is reserved");
        return;
    }
    Node *node = calloc(1, sizeof *node);
    if (!node) {
        puts("Error: Out of memory");
        return;
    }
    node->id = id;
    node->socket = open_socket(context);
    char endpoint[128];
    size_t length = sizeof endpoint;
    if (!node->socket || zmq_bind(node->socket, "tcp://127.0.0.1:*") ||
        zmq_getsockopt(node->socket, ZMQ_LAST_ENDPOINT, endpoint, &length))
        goto fail;

    char *args[] = {"./worker", endpoint, NULL};
    pid_t child;
    if (posix_spawn(&child, args[0], NULL, NULL, args, environ)) goto fail;
    node->pid = child;
    Header message;
    if (zmq_recv(node->socket, &message, sizeof message, 0) != sizeof message ||
        message.operation != READY || !alive(node)) goto fail;
    node->available = true;
    node->next = *slot;
    *slot = node;
    printf("Ok: %ld\n", (long)child);
    return;

fail:
    disconnect_node(node);
    free(node);
    puts("Error: Could not start node");
}

static bool stop_node(Node *node) {
    if (!alive(node) || send_header(node->socket, STOP, 0) < 0) return false;
    int64_t deadline = now_ms() + TIMEOUT_MS;
    while (now_ms() < deadline) {
        int status;
        pid_t pid = waitpid(node->pid, &status, WNOHANG);
        if (pid > 0) {
            node->pid = 0;
            return WIFEXITED(status) && WEXITSTATUS(status) == 0;
        }
        if (pid < 0 && errno != EINTR) return false;
        nanosleep(&(struct timespec){.tv_nsec = 10000000}, NULL);
    }
    return false;
}

static void start_job(Node *node) {
    Command *job = node->first;
    if (!job || node->job_tag) return;
    node->job_tag = ++sequence;
    if (send_header(node->socket, EXEC, node->job_tag) < 0 ||
        zmq_send(node->socket, job->text, strlen(job->text), ZMQ_SNDMORE) < 0 ||
        zmq_send(node->socket, job->pattern, strlen(job->pattern), 0) < 0) {
        disconnect_node(node);
        return;
    }
    free(job->text);
    free(job->pattern);
    job->text = job->pattern = NULL;
    node->last_activity = now_ms();
}

static void receive_reply(Node *node) {
    Header reply;
    if (zmq_recv(node->socket, &reply, sizeof reply, 0) != sizeof reply) {
        disconnect_node(node);
        return;
    }
    node->last_activity = now_ms();
    if (reply.operation == PONG) {
        if (reply.tag == node->ping_tag) {
            node->available = true;
            node->ping_tag = 0;
        }
        return;
    }
    if (!node->job_tag || reply.tag != node->job_tag) {
        disconnect_node(node);
        return;
    }
    if (reply.operation == PART) {
        char data[CHUNK_SIZE];
        int n = zmq_recv(node->socket, data, sizeof data, 0);
        if (!node->result) node->result = tmpfile();
        if (n <= 0 || (size_t)n > sizeof data || !node->result ||
            fwrite(data, 1, n, node->result) != (size_t)n) {
            finish_job(node, "Could not store result");
            disconnect_node(node);
        }
    } else {
        finish_job(node, reply.operation == DONE ? NULL : "Search failed");
        start_job(node);
    }
}

static void ping(Node *node) {
    node->available = false;
    if (!alive(node)) {
        disconnect_node(node);
        return;
    }
    node->ping_tag = ++sequence;
    if (send_header(node->socket, PING, node->ping_tag) < 0) {
        disconnect_node(node);
        return;
    }
    node->ping_deadline = now_ms() + TIMEOUT_MS;
}

static void print_unavailable(void) {
    bool found = false;
    printf("Ok: ");
    for (Node *node = nodes; node; node = node->next) {
        if (!node->available) {
            printf("%s%d", found ? ";" : "", node->id);
            found = true;
        }
    }
    puts(found ? "" : "-1");
}

// Список отсортирован по id. Поиск места вставки одновременно находит дубликаты.
static void handle_command(Command *command) {
    int id = command->id;
    Node **slot = &nodes;
    while (*slot && (*slot)->id < id) slot = &(*slot)->next;
    Node *node = *slot && (*slot)->id == id ? *slot : NULL;
    switch (command->type) {
    case CREATE_NODE:
        if (node) puts("Error: Already exists");
        else create_node(slot, id);
        break;
    case REMOVE_NODE:
        if (!node) {
            puts("Error: Not found");
        } else if (!stop_node(node)) {
            puts("Error: Node is unavailable");
        } else {
            *slot = node->next;
            disconnect_node(node);
            free(node);
            puts("Ok");
        }
        break;
    case SEARCH:
        if (!command->text || !command->pattern || !*command->pattern) {
            printf("Error:%d: Invalid text or pattern\n", id);
        } else if (!node) {
            printf("Error:%d: Not found\n", id);
        } else if (!alive(node) || (!node->available && !node->ping_tag)) {
            printf("Error:%d: Node is unavailable\n", id);
        } else {
            if (node->last) node->last->next = command;
            else node->first = command;
            node->last = command;
            start_job(node);
            return;
        }
        break;
    default:
        puts("Error: Invalid command or arguments");
    }
    free_command(command);
}

static void run(int input) {
    bool reading = true, checking = false;
    for (;;) {
        bool jobs = false, pending = false;
        int count = 0;
        for (Node *node = nodes; node; node = node->next) {
            if (!node->socket) continue;
            if (!alive(node)) {
                disconnect_node(node);
                continue;
            }
            if (node->ping_tag && now_ms() >= node->ping_deadline) {
                node->ping_tag = 0;
                if (node->first) {
                    disconnect_node(node);
                    continue;
                }
            }
            if (node->first && !node->ping_tag && now_ms() - node->last_activity >= TIMEOUT_MS)
                ping(node);
            if (node->socket) ++count;
            if (node->first) jobs = true;
            if (node->ping_tag) pending = true;
        }
        if (checking && !pending) {
            print_unavailable();
            checking = false;
        }
        if (!reading && !jobs) break;

        // На время pingall принимаем ответы всех узлов, команды остаются в канале.
        bool accept_input = reading && !checking;
        zmq_pollitem_t *items = calloc(count + 1, sizeof *items);
        if (!items) {
            perror("calloc");
            break;
        }
        int i = 0;
        for (Node *node = nodes; node; node = node->next) {
            if (node->socket)
                items[i++] = (zmq_pollitem_t){node->socket, 0, ZMQ_POLLIN, 0};
        }
        if (accept_input) items[i++] = (zmq_pollitem_t){NULL, input, ZMQ_POLLIN, 0};
        int ready = zmq_poll(items, i, 100);
        if (ready < 0) {
            free(items);
            if (errno == EINTR) continue;
            perror("zmq_poll");
            break;
        }
        i = 0;
        for (Node *node = nodes; node; node = node->next) {
            if (node->socket && (items[i++].revents & ZMQ_POLLIN)) receive_reply(node);
        }
        if (accept_input && items[count].revents) {
            Command *command;
            ssize_t n = read(input, &command, sizeof command);
            if (n == sizeof command) {
                if (command->type == QUIT) {
                    reading = false;
                    free_command(command);
                } else if (command->type == PING_ALL) {
                    checking = true;
                    for (Node *node = nodes; node; node = node->next) ping(node);
                    free_command(command);
                } else {
                    handle_command(command);
                }
            } else if (n == 0 || errno != EINTR) {
                reading = false;
            }
        }
        free(items);
    }
}

int main(void) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    context = zmq_ctx_new();
    if (!context) return 1;
    int input[2];
    if (pipe2(input, O_CLOEXEC)) {
        perror("pipe2");
        zmq_ctx_term(context);
        return 1;
    }
    pthread_t reader;
    if (pthread_create(&reader, NULL, read_commands, &input[1])) {
        close(input[0]);
        close(input[1]);
        zmq_ctx_term(context);
        return 1;
    }
    run(input[0]);
    close(input[0]);
    pthread_join(reader, NULL);
    while (nodes) {
        Node *next = nodes->next;
        stop_node(nodes);
        disconnect_node(nodes);
        free(nodes);
        nodes = next;
    }
    zmq_ctx_term(context);
    return 0;
}
