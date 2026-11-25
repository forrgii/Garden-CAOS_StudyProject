#include "common.h"

int sock = 0;
volatile sig_atomic_t stop = 0;

void handle_sigint(int sig) {
    (void)sig;
    stop = 1;
}

void log_msg(const char* role, int id, const char* msg) {
    printf("[%s %d] %s\n", role, id, msg);
    fflush(stdout);
}

int main(int argc, char** argv) {
    if (argc < 3) {
        printf("Usage: %s <flower|gardener|observer> <id>\n", argv[0]);
        return 1;
    }

    ClientRole role = ROLE_OBSERVER;
    if (strcmp(argv[1], "flower") == 0) role = ROLE_FLOWER;
    else if (strcmp(argv[1], "gardener") == 0) role = ROLE_GARDENER;
    
    int id = atoi(argv[2]);
    signal(SIGINT, handle_sigint);

    sock = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in serv_addr;
    serv_addr.sin_family = AF_INET;
    serv_addr.sin_port = htons(PORT);
    inet_pton(AF_INET, "127.0.0.1", &serv_addr.sin_addr);

    if (connect(sock, (struct sockaddr*)&serv_addr, sizeof(serv_addr)) < 0) {
        printf("Connection Failed\n");
        return 1;
    }

    // Регистрация
    Packet reg;
    reg.type = MSG_REGISTER;
    reg.role = role;
    reg.id = id;
    send(sock, &reg, sizeof(Packet), 0);

    double moisture = 100.0;
    int drying_tick = 0;

    while (!stop) {
        Packet pkt;
        struct timeval tv = {0, TICK_MS * 1000};
        fd_set readfds;
        FD_ZERO(&readfds);
        FD_SET(sock, &readfds);

        int activity = select(sock + 1, &readfds, NULL, NULL, &tv);
        (void)activity; // Подавляем warning

        if (FD_ISSET(sock, &readfds)) {
            int valread = recv(sock, &pkt, sizeof(Packet), 0);
            if (valread == 0) {
                log_msg(argv[1], id, "Server closed the connection. Exiting gracefully.");
                break;
            }

            if (pkt.type == MSG_SHUTDOWN) {
                log_msg(argv[1], id, "Received SHUTDOWN from server. Exiting.");
                break;
            }

            if (role == ROLE_OBSERVER && pkt.type == MSG_OBSERVER_DATA) {
                printf("[Observer] %s\n", pkt.text);
            }
            
            if (role == ROLE_FLOWER && pkt.type == MSG_UPDATE_CLIENT) {
                moisture = pkt.moisture;
                log_msg(argv[1], id, "I have been watered! Moisture is 100.");
            }

            if (role == ROLE_GARDENER && pkt.type == MSG_ASSIGN_JOB) {
                char buf[100];
                snprintf(buf, sizeof(buf), "Going to water flower %d...", pkt.id);
                log_msg(argv[1], id, buf);
                
                sleep(2); // Процесс полива
                
                Packet done;
                done.type = MSG_JOB_DONE;
                done.id = pkt.id;
                send(sock, &done, sizeof(Packet), 0);
                log_msg(argv[1], id, "Finished watering.");
            }
        }

        // Логика цветка (раз в такт)
                // Логика цветка (раз в такт)
        if (role == ROLE_FLOWER) {
            drying_tick++;
            if (drying_tick >= 10) { // Раз в секунду
                drying_tick = 0;
                moisture -= 5.0; // СОХНЕТ БЫСТРЕЕ (было 1.5)
                
                char buf[100];
                snprintf(buf, sizeof(buf), "Drying... Moisture: %.1f", moisture);
                log_msg(argv[1], id, buf);

                if (moisture <= 40.0) {
                    log_msg(argv[1], id, "I am wilting! Requesting water...");
                    Packet req;
                    req.type = MSG_REQ_WATER;
                    req.id = id;
                    send(sock, &req, sizeof(Packet), 0);
                    moisture = 60.0; // Ждем садовника, чтобы не спамить запросами
                }
            }
        }
    }

    close(sock);
    return 0;
}