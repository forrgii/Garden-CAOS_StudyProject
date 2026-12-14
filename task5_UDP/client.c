/*
 * client.c — UDP-клиент модели «Умные цветы».
 *
 * Запуск:
 *   ./client <ip> <port> <role> [id]
 * где <role> = flower | gardener | observer
 *     [id]   — числовой идентификатор (для flower и gardener)
 *
 * Поведение зависит от роли:
 *   - flower:   раз в секунду теряет влажность; при <30% просит полив.
 *   - gardener: ждёт назначения; «поливает» 2 сек; отчитывается.
 *   - observer: пассивно принимает MSG_OBSERVER_DATA и печатает их.
 *
 * При получении MSG_SHUTDOWN клиент завершается (graceful shutdown).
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
#include <sys/select.h>
#include <netinet/in.h>

#include "common.h"

static volatile sig_atomic_t g_running = 1;
static int g_sock = -1;
static struct sockaddr_in g_srv;

static void on_sigint(int sig) {
    (void)sig;
    g_running = 0;
}

/* Отправка пакета на сервер */
static void send_packet(const Packet *pkt) {
    sendto(g_sock, pkt, sizeof(*pkt), 0,
           (const struct sockaddr *)&g_srv, sizeof(g_srv));
}

/*
 * Приём пакета с таймаутом через select().
 * Возвращает 0 — пакет получен; -1 — таймаут/ошибка.
 */
static int recv_packet_timeout(Packet *pkt, int timeout_ms) {
    fd_set fds;
    FD_ZERO(&fds);
    FD_SET(g_sock, &fds);

    struct timeval tv;
    tv.tv_sec  = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;

    int r = select(g_sock + 1, &fds, NULL, NULL, &tv);
    if (r <= 0) return -1;

    struct sockaddr_in from;
    socklen_t fl = sizeof(from);
    ssize_t n = recvfrom(g_sock, pkt, sizeof(*pkt), 0,
                         (struct sockaddr *)&from, &fl);
    if (n <= 0) return -1;
    return 0;
}

/* ---------- Роль: НАБЛЮДАТЕЛЬ ---------- */
static void run_observer(void) {
    /* Регистрируемся */
    Packet reg;
    memset(&reg, 0, sizeof(reg));
    reg.type = MSG_REGISTER;
    reg.role = ROLE_OBSERVER;
    send_packet(&reg);
    printf("[OBSERVER] Registered, listening...\n");
    fflush(stdout);

    while (g_running) {
        Packet pkt;
        if (recv_packet_timeout(&pkt, 500) < 0) continue;

        if (pkt.type == MSG_SHUTDOWN) {
            printf("[OBSERVER] Server shutdown. Exiting.\n");
            fflush(stdout);
            return;
        }
        if (pkt.type == MSG_OBSERVER_DATA) {
            time_t now = time(NULL);
            char tb[32];
            strftime(tb, sizeof(tb), "%H:%M:%S", localtime(&now));
            printf("[%s][OBSERVER] %s\n", tb, pkt.text);
            fflush(stdout);
        }
    }
}

/* ---------- Роль: ЦВЕТОК ---------- */
static void run_flower(int id) {
    /* Разные цветы — разные семена ГПСЧ */
    srand((unsigned)time(NULL) ^ (unsigned)(getpid() * 1000) ^ (unsigned)id);

    double moisture = MOISTURE_INIT_MIN +
                      (rand() % (int)(MOISTURE_INIT_MAX - MOISTURE_INIT_MIN + 1));

    /* Регистрируемся */
    Packet reg;
    memset(&reg, 0, sizeof(reg));
    reg.type = MSG_REGISTER;
    reg.role = ROLE_FLOWER;
    reg.id = id;
    reg.moisture = moisture;
    send_packet(&reg);
    printf("[FLOWER %d] Registered, initial moisture=%.1f%%\n",
           id, moisture);
    fflush(stdout);

    time_t last_drop = time(NULL);

    while (g_running) {
        /* 1) Принять входящее (обновление/шутдаун) */
        Packet pkt;
        if (recv_packet_timeout(&pkt, 200) == 0) {
            if (pkt.type == MSG_SHUTDOWN) {
                printf("[FLOWER %d] Server shutdown. Exiting.\n", id);
                fflush(stdout);
                return;
            }
            if (pkt.type == MSG_UPDATE_CLIENT) {
                moisture = pkt.moisture;
                printf("[FLOWER %d] Watered! Moisture=%.1f%%\n",
                       id, moisture);
                fflush(stdout);
            }
            if (pkt.type == MSG_NO_GARDENER) {
                printf("[FLOWER %d] No gardener available, waiting...\n", id);
                fflush(stdout);
            }
        }

        /* 2) Раз в секунду — испарение */
        time_t now = time(NULL);
        if (now - last_drop >= 1) {
            last_drop = now;
            double drop = MOISTURE_DECAY_MIN +
                          (rand() % (int)(MOISTURE_DECAY_MAX - MOISTURE_DECAY_MIN + 1));
            moisture -= drop;
            if (moisture < 0) moisture = 0;

            printf("[FLOWER %d] Moisture=%.1f%% (-%.0f)\n",
                   id, moisture, drop);
            fflush(stdout);

            if (moisture < MOISTURE_THRESHOLD) {
                Packet req;
                memset(&req, 0, sizeof(req));
                req.type = MSG_REQ_WATER;
                req.role = ROLE_FLOWER;
                req.id = id;
                req.moisture = moisture;
                send_packet(&req);
                printf("[FLOWER %d] Requested watering (%.1f%%)\n",
                       id, moisture);
                fflush(stdout);
            } else {
                Packet st;
                memset(&st, 0, sizeof(st));
                st.type = MSG_FLOWER_STATE;
                st.role = ROLE_FLOWER;
                st.id = id;
                st.moisture = moisture;
                send_packet(&st);
            }
        }
    }
}

/* ---------- Роль: САДОВНИК ---------- */
static void run_gardener(int id) {
    Packet reg;
    memset(&reg, 0, sizeof(reg));
    reg.type = MSG_REGISTER;
    reg.role = ROLE_GARDENER;
    reg.id = id;
    send_packet(&reg);
    printf("[GARDENER %d] Registered, waiting for jobs...\n", id);
    fflush(stdout);

    while (g_running) {
        Packet pkt;
        if (recv_packet_timeout(&pkt, 500) < 0) continue;

        if (pkt.type == MSG_SHUTDOWN) {
            printf("[GARDENER %d] Server shutdown. Exiting.\n", id);
            fflush(stdout);
            return;
        }
        if (pkt.type == MSG_ASSIGN_JOB) {
            printf("[GARDENER %d] Watering flower %d...\n", id, pkt.id);
            fflush(stdout);

            /* «Поливаем» 2 секунды, но прерываемо по SHUTDOWN */
            time_t start = time(NULL);
            int interrupted = 0;
            while (g_running && (time(NULL) - start) < WATER_TIME_SEC) {
                Packet tmp;
                if (recv_packet_timeout(&tmp, 200) == 0 &&
                    tmp.type == MSG_SHUTDOWN) {
                    printf("[GARDENER %d] Shutdown during watering. Exiting.\n",
                           id);
                    fflush(stdout);
                    interrupted = 1;
                    break;
                }
            }
            if (interrupted) return;

            Packet done;
            memset(&done, 0, sizeof(done));
            done.type = MSG_JOB_DONE;
            done.role = ROLE_GARDENER;
            done.id = pkt.id;
            send_packet(&done);
            printf("[GARDENER %d] Finished watering flower %d\n",
                   id, pkt.id);
            fflush(stdout);
        }
    }
}

int main(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr,
            "Usage: %s <server_ip> <port> <role> [id]\n"
            "  roles: flower | gardener | observer\n",
            argv[0]);
        return 1;
    }

    const char *ip = argv[1];
    int port = atoi(argv[2]);
    const char *role = argv[3];
    int id = (argc > 4) ? atoi(argv[4]) : 1;

    g_sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (g_sock < 0) { perror("socket"); return 1; }

    memset(&g_srv, 0, sizeof(g_srv));
    g_srv.sin_family = AF_INET;
    g_srv.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &g_srv.sin_addr) != 1) {
        fprintf(stderr, "Invalid IP: %s\n", ip);
        close(g_sock);
        return 1;
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_sigint;
    sigaction(SIGINT, &sa, NULL);

    if (strcmp(role, "observer") == 0) {
        run_observer();
    } else if (strcmp(role, "flower") == 0) {
        run_flower(id);
    } else if (strcmp(role, "gardener") == 0) {
        run_gardener(id);
    } else {
        fprintf(stderr, "Unknown role: %s\n", role);
        close(g_sock);
        return 1;
    }

    close(g_sock);
    return 0;
}