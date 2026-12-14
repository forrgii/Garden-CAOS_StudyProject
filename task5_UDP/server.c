/*
 * server.c — UDP-сервер модели «Умные цветы».
 *
 * Хранит состояние: цветы, садовники, наблюдатели.
 * Обрабатывает датаграммы в одном цикле recvfrom().
 * При SIGINT рассылает MSG_SHUTDOWN всем известным адресам
 * (корректное завершение клиентов — бонус на >8 баллов).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <time.h>
#include <errno.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <netinet/in.h>

#include "common.h"

/* Глобальный флаг работы; выставляется в 0 обработчиком SIGINT */
static volatile sig_atomic_t g_running = 1;

/* Единственный UDP-сокет сервера */
static int g_sock = -1;

/* ---- Таблицы участников ---- */

/* Цветок: адрес + id + текущая влажность */
typedef struct {
    struct sockaddr_in addr;
    int    id;
    int    used;
    double moisture;
    time_t last_seen;
} Flower;

/* Садовник: адрес + id + занятость */
typedef struct {
    struct sockaddr_in addr;
    int id;
    int used;
    int busy;
    int current_flower_id;  /* какому цветку назначен */
} Gardener;

/* Наблюдатель: только адрес (id не нужен) */
typedef struct {
    struct sockaddr_in addr;
    int    used;
    time_t last_seen;
} Observer;

static Flower   g_flowers[MAX_FLOWERS];
static Gardener g_gardeners[MAX_GARDENERS];
static Observer g_observers[MAX_OBSERVERS];

/* Обработчик SIGINT: просто просим цикл завершиться */
static void on_sigint(int sig) {
    (void)sig;
    g_running = 0;
}

/* Сравнение двух sockaddr_in по IP и порту */
static int addr_eq(const struct sockaddr_in *a, const struct sockaddr_in *b) {
    return a->sin_addr.s_addr == b->sin_addr.s_addr &&
           a->sin_port        == b->sin_port;
}

/* Поиск цветка по id */
static Flower *find_flower_by_id(int id) {
    for (int i = 0; i < MAX_FLOWERS; i++)
        if (g_flowers[i].used && g_flowers[i].id == id)
            return &g_flowers[i];
    return NULL;
}

/* Поиск цветка по адресу */
static Flower *find_flower_by_addr(const struct sockaddr_in *a) {
    for (int i = 0; i < MAX_FLOWERS; i++)
        if (g_flowers[i].used && addr_eq(&g_flowers[i].addr, a))
            return &g_flowers[i];
    return NULL;
}

/* Поиск садовника по адресу */
static Gardener *find_gardener_by_addr(const struct sockaddr_in *a) {
    for (int i = 0; i < MAX_GARDENERS; i++)
        if (g_gardeners[i].used && addr_eq(&g_gardeners[i].addr, a))
            return &g_gardeners[i];
    return NULL;
}

/* Поиск наблюдателя по адресу */
static Observer *find_observer(const struct sockaddr_in *a) {
    for (int i = 0; i < MAX_OBSERVERS; i++)
        if (g_observers[i].used && addr_eq(&g_observers[i].addr, a))
            return &g_observers[i];
    return NULL;
}

/* Найти свободного садовника */
static Gardener *find_free_gardener(void) {
    for (int i = 0; i < MAX_GARDENERS; i++)
        if (g_gardeners[i].used && !g_gardeners[i].busy)
            return &g_gardeners[i];
    return NULL;
}

/* Отправка пакета по адресу */
static void send_to(const struct sockaddr_in *addr, const Packet *pkt) {
    sendto(g_sock, pkt, sizeof(*pkt), 0,
           (const struct sockaddr *)addr, sizeof(*addr));
}

/* Рассылка текстового статуса всем наблюдателям */
static void broadcast_observers(const char *text) {
    Packet pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.type = MSG_OBSERVER_DATA;
    pkt.role = ROLE_OBSERVER;
    strncpy(pkt.text, text, sizeof(pkt.text) - 1);

    for (int i = 0; i < MAX_OBSERVERS; i++)
        if (g_observers[i].used)
            send_to(&g_observers[i].addr, &pkt);
}

/* Регистрация цветка: сначала по id (переподключение), потом по адресу */
static void register_flower(const struct sockaddr_in *addr, int id, double moisture) {
    for (int i = 0; i < MAX_FLOWERS; i++) {
        if (g_flowers[i].used && g_flowers[i].id == id) {
            g_flowers[i].addr = *addr;
            g_flowers[i].moisture = moisture;
            g_flowers[i].last_seen = time(NULL);
            return;
        }
    }
    for (int i = 0; i < MAX_FLOWERS; i++) {
        if (!g_flowers[i].used) {
            g_flowers[i].used = 1;
            g_flowers[i].addr = *addr;
            g_flowers[i].id = id;
            g_flowers[i].moisture = moisture;
            g_flowers[i].last_seen = time(NULL);
            return;
        }
    }
}

/* Регистрация садовника */
static void register_gardener(const struct sockaddr_in *addr, int id) {
    for (int i = 0; i < MAX_GARDENERS; i++) {
        if (g_gardeners[i].used && g_gardeners[i].id == id) {
            g_gardeners[i].addr = *addr;
            return;
        }
    }
    for (int i = 0; i < MAX_GARDENERS; i++) {
        if (!g_gardeners[i].used) {
            g_gardeners[i].used = 1;
            g_gardeners[i].addr = *addr;
            g_gardeners[i].id = id;
            g_gardeners[i].busy = 0;
            return;
        }
    }
}

/* Регистрация наблюдателя */
static void register_observer(const struct sockaddr_in *addr) {
    Observer *o = find_observer(addr);
    if (o) { o->last_seen = time(NULL); return; }
    for (int i = 0; i < MAX_OBSERVERS; i++) {
        if (!g_observers[i].used) {
            g_observers[i].used = 1;
            g_observers[i].addr = *addr;
            g_observers[i].last_seen = time(NULL);
            return;
        }
    }
}

/* Подсчёт активных сущностей */
static int count_flowers(void) {
    int c = 0;
    for (int i = 0; i < MAX_FLOWERS; i++) if (g_flowers[i].used) c++;
    return c;
}
static int count_gardeners(void) {
    int c = 0;
    for (int i = 0; i < MAX_GARDENERS; i++) if (g_gardeners[i].used) c++;
    return c;
}

int main(int argc, char **argv) {
    /* Порт можно задать аргументом командной строки */
    int port = DEFAULT_PORT;
    if (argc > 1) port = atoi(argv[1]);

    /* Создаём UDP-сокет */
    g_sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (g_sock < 0) { perror("socket"); return 1; }

    int opt = 1;
    setsockopt(g_sock, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    /* Привязываем к INADDR_ANY:port */
    struct sockaddr_in srv;
    memset(&srv, 0, sizeof(srv));
    srv.sin_family = AF_INET;
    srv.sin_addr.s_addr = INADDR_ANY;
    srv.sin_port = htons((uint16_t)port);

    if (bind(g_sock, (struct sockaddr *)&srv, sizeof(srv)) < 0) {
        perror("bind");
        close(g_sock);
        return 1;
    }

    /* Устанавливаем обработчик SIGINT */
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_sigint;
    sigaction(SIGINT, &sa, NULL);

    printf("[SERVER] UDP garden server listening on port %d\n", port);
    fflush(stdout);

    /* Главный цикл приёма датаграмм */
    while (g_running) {
        Packet pkt;
        struct sockaddr_in from;
        socklen_t fromlen = sizeof(from);

        ssize_t n = recvfrom(g_sock, &pkt, sizeof(pkt), 0,
                             (struct sockaddr *)&from, &fromlen);
        if (n < 0) {
            if (errno == EINTR) continue;   /* прервано сигналом */
            perror("recvfrom");
            break;
        }
        if (n == 0) continue;

        char from_ip[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &from.sin_addr, from_ip, sizeof(from_ip));

        switch (pkt.type) {
        case MSG_REGISTER:
            if (pkt.role == ROLE_FLOWER) {
                register_flower(&from, pkt.id, pkt.moisture);
                printf("[SERVER] Flower %d registered (moisture=%.1f%%)\n",
                       pkt.id, pkt.moisture);
                fflush(stdout);
                char m[256];
                snprintf(m, sizeof(m), "Flower %d connected, moisture=%.1f%%",
                         pkt.id, pkt.moisture);
                broadcast_observers(m);
            } else if (pkt.role == ROLE_GARDENER) {
                register_gardener(&from, pkt.id);
                printf("[SERVER] Gardener %d registered\n", pkt.id);
                fflush(stdout);
                char m[256];
                snprintf(m, sizeof(m), "Gardener %d connected", pkt.id);
                broadcast_observers(m);
            } else if (pkt.role == ROLE_OBSERVER) {
                register_observer(&from);
                printf("[SERVER] Observer registered from %s:%d\n",
                       from_ip, ntohs(from.sin_port));
                fflush(stdout);
                /* Шлём приветственный статус новому наблюдателю */
                Packet st;
                memset(&st, 0, sizeof(st));
                st.type = MSG_OBSERVER_DATA;
                st.role = ROLE_OBSERVER;
                snprintf(st.text, sizeof(st.text),
                         "Connected to garden: %d flowers, %d gardeners",
                         count_flowers(), count_gardeners());
                send_to(&from, &st);
            }
            break;

        case MSG_FLOWER_STATE: {
            Flower *f = find_flower_by_id(pkt.id);
            if (!f) {
                /* Авто-регистрация, если цветок не представился */
                register_flower(&from, pkt.id, pkt.moisture);
                f = find_flower_by_id(pkt.id);
            }
            if (f) f->moisture = pkt.moisture;
            printf("[SERVER] Flower %d state: %.1f%%\n", pkt.id, pkt.moisture);
            fflush(stdout);
            char m[256];
            snprintf(m, sizeof(m), "Flower %d moisture=%.1f%%",
                     pkt.id, pkt.moisture);
            broadcast_observers(m);
            break;
        }

        case MSG_REQ_WATER: {
            Flower *f = find_flower_by_id(pkt.id);
            if (!f) {
                register_flower(&from, pkt.id, pkt.moisture);
                f = find_flower_by_id(pkt.id);
            }
            printf("[SERVER] Flower %d requests water (%.1f%%)\n",
                   pkt.id, pkt.moisture);
            fflush(stdout);

            /* Проверяем: не назначен ли уже садовник этому цветку */
            int already = 0;
            for (int i = 0; i < MAX_GARDENERS; i++) {
                if (g_gardeners[i].used && g_gardeners[i].busy &&
                    g_gardeners[i].current_flower_id == pkt.id) {
                    already = 1;
                    break;
                }
            }
            if (already) break;

            Gardener *g = find_free_gardener();
            if (g) {
                g->busy = 1;
                g->current_flower_id = pkt.id;

                Packet job;
                memset(&job, 0, sizeof(job));
                job.type = MSG_ASSIGN_JOB;
                job.role = ROLE_GARDENER;
                job.id = pkt.id;
                send_to(&g->addr, &job);

                printf("[SERVER] Assigned Flower %d -> Gardener %d\n",
                       pkt.id, g->id);
                fflush(stdout);
                char m[256];
                snprintf(m, sizeof(m),
                         "Gardener %d assigned to flower %d", g->id, pkt.id);
                broadcast_observers(m);
            } else {
                Packet no_g;
                memset(&no_g, 0, sizeof(no_g));
                no_g.type = MSG_NO_GARDENER;
                no_g.id = pkt.id;
                send_to(&from, &no_g);

                printf("[SERVER] No free gardener for Flower %d\n", pkt.id);
                fflush(stdout);
                broadcast_observers("No free gardener available");
            }
            break;
        }

        case MSG_JOB_DONE: {
            printf("[SERVER] Gardener finished Flower %d\n", pkt.id);
            fflush(stdout);

            Gardener *g = find_gardener_by_addr(&from);
            if (g) { g->busy = 0; g->current_flower_id = 0; }

            Flower *f = find_flower_by_id(pkt.id);
            if (f) {
                f->moisture = MOISTURE_WATERED;
                Packet upd;
                memset(&upd, 0, sizeof(upd));
                upd.type = MSG_UPDATE_CLIENT;
                upd.id = pkt.id;
                upd.moisture = MOISTURE_WATERED;
                send_to(&f->addr, &upd);
            }
            char m[256];
            snprintf(m, sizeof(m), "Flower %d watered! Moisture=%.0f%%",
                     pkt.id, MOISTURE_WATERED);
            broadcast_observers(m);
            break;
        }

        default:
            printf("[SERVER] Unknown message type %d from %s\n",
                   pkt.type, from_ip);
            fflush(stdout);
            break;
        }
    }

    /* --- Корректное завершение --- */
    printf("[SERVER] Shutting down...\n");
    fflush(stdout);

    Packet shut;
    memset(&shut, 0, sizeof(shut));
    shut.type = MSG_SHUTDOWN;
    strncpy(shut.text, "Server shutting down", sizeof(shut.text) - 1);

    /* Повторяем рассылку, чтобы увеличить шанс доставки в UDP */
    for (int attempt = 0; attempt < 3; attempt++) {
        for (int i = 0; i < MAX_OBSERVERS; i++)
            if (g_observers[i].used) send_to(&g_observers[i].addr, &shut);
        for (int i = 0; i < MAX_FLOWERS; i++)
            if (g_flowers[i].used) send_to(&g_flowers[i].addr, &shut);
        for (int i = 0; i < MAX_GARDENERS; i++)
            if (g_gardeners[i].used) send_to(&g_gardeners[i].addr, &shut);
        usleep(100000);   /* 100 мс */
    }

    printf("[SERVER] Shutdown complete.\n");
    close(g_sock);
    return 0;
}