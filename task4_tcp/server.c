#include "common.h"

typedef struct {
    int fd;
    ClientRole role;
    int id;
    double moisture;
    int is_busy;
} ClientInfo;

ClientInfo clients[MAX_CLIENTS];
int server_fd;
volatile sig_atomic_t stop = 0;

void handle_sigint(int sig) {
    (void)sig;
    stop = 1;
}

void broadcast_to_observers(const char* text) {
    Packet pkt;
    pkt.type = MSG_OBSERVER_DATA;
    strncpy(pkt.text, text, sizeof(pkt.text) - 1);
    
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i].fd > 0 && clients[i].role == ROLE_OBSERVER) {
            send(clients[i].fd, &pkt, sizeof(Packet), 0);
        }
    }
}

int main() {
    setbuf(stdout, NULL); // Отключаем буферизацию
    signal(SIGINT, handle_sigint);
    memset(clients, 0, sizeof(clients));

    server_fd = socket(AF_INET, SOCK_STREAM, 0);
    int opt = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in address;
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;
    address.sin_port = htons(PORT);

    bind(server_fd, (struct sockaddr*)&address, sizeof(address));
    listen(server_fd, 10);
    
    printf("[Server] Started on port %d. Waiting for clients...\n", PORT);
    broadcast_to_observers("Server started. Simulation beginning.");

    int tick = 0;
    while (!stop) {
        fd_set readfds;
        FD_ZERO(&readfds);
        FD_SET(server_fd, &readfds);
        int max_sd = server_fd;

        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (clients[i].fd > 0) {
                FD_SET(clients[i].fd, &readfds);
                if (clients[i].fd > max_sd) max_sd = clients[i].fd;
            }
        }

        struct timeval tv = {0, TICK_MS * 1000};
        int activity = select(max_sd + 1, &readfds, NULL, NULL, &tv);
        (void)activity; // Подавляем warning

        // Новая клиентская сессия
        if (FD_ISSET(server_fd, &readfds)) {
            int new_socket = accept(server_fd, NULL, NULL);
            for (int i = 0; i < MAX_CLIENTS; i++) {
                if (clients[i].fd == 0) {
                    clients[i].fd = new_socket;
                    clients[i].role = ROLE_OBSERVER; // Временная роль до регистрации
                    break;
                }
            }
        }

        // Чтение от клиентов
        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (clients[i].fd > 0 && FD_ISSET(clients[i].fd, &readfds)) {
                Packet pkt;
                int valread = recv(clients[i].fd, &pkt, sizeof(Packet), 0);
                
                if (valread == 0) {
                    // Клиент отключился (важно для 8 баллов)
                    printf("[Server] Client disconnected (fd: %d)\n", clients[i].fd);
                    close(clients[i].fd);
                    clients[i].fd = 0;
                    broadcast_to_observers("An observer/entity disconnected.");
                } else {
                    if (pkt.type == MSG_REGISTER) {
                        clients[i].role = pkt.role;
                        clients[i].id = pkt.id;
                        clients[i].moisture = 100.0;
                        printf("[Server] Registered client role=%d id=%d\n", pkt.role, pkt.id);
                    } else if (pkt.type == MSG_REQ_WATER) {
                        // Ищем свободного садовника
                        for (int j = 0; j < MAX_CLIENTS; j++) {
                            if (clients[j].fd > 0 && clients[j].role == ROLE_GARDENER && !clients[j].is_busy) {
                                clients[j].is_busy = 1;
                                Packet job;
                                job.type = MSG_ASSIGN_JOB;
                                job.id = clients[i].id;
                                send(clients[j].fd, &job, sizeof(Packet), 0);
                                break;
                            }
                        }
                    } else if (pkt.type == MSG_JOB_DONE) {
                        // Садовник закончил
                        clients[i].is_busy = 0;
                        // Обновляем цветок
                        for (int j = 0; j < MAX_CLIENTS; j++) {
                            if (clients[j].fd > 0 && clients[j].role == ROLE_FLOWER && clients[j].id == pkt.id) {
                                Packet update;
                                update.type = MSG_UPDATE_CLIENT;
                                update.moisture = 100.0;
                                send(clients[j].fd, &update, sizeof(Packet), 0);
                                break;
                            }
                        }
                    }
                }
            }
        }

        // Рассылка наблюдателям каждый такт
        if (tick % 10 == 0) { // Раз в секунду
            char status[256];
            snprintf(status, sizeof(status), "Tick %d: System is running normally.", tick);
            broadcast_to_observers(status);
        }
        
        tick++;
    }

    // Бонус: >8 баллов - корректное завершение клиентов
    printf("\n[Server] Shutting down. Notifying all clients...\n");
    Packet shutdown_pkt;
    shutdown_pkt.type = MSG_SHUTDOWN;
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i].fd > 0) {
            send(clients[i].fd, &shutdown_pkt, sizeof(Packet), 0);
            close(clients[i].fd);
        }
    }
    close(server_fd);
    return 0;
}