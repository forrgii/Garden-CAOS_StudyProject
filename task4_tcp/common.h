#ifndef COMMON_H
#define COMMON_H

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <pthread.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <signal.h>
#include <time.h>

#define PORT 8080
#define MAX_CLIENTS 50
#define TICK_MS 100

// Роли клиентов
typedef enum {
    ROLE_FLOWER = 0,
    ROLE_GARDENER = 1,
    ROLE_OBSERVER = 2
} ClientRole;

// Типы сообщений
typedef enum {
    MSG_REGISTER = 0,
    MSG_FLOWER_STATE = 1,  // От цветка: "я сохну"
    MSG_REQ_WATER = 2,     // От цветка: "полейте меня"
    MSG_ASSIGN_JOB = 3,    // От сервера садовнику: "полей цветок X"
    MSG_JOB_DONE = 4,      // От садовника: "я полил"
    MSG_UPDATE_CLIENT = 5, // От сервера цветку: "тебя полили, влажность 100"
    MSG_OBSERVER_DATA = 6, // От сервера наблюдателю: полный снимок
    MSG_SHUTDOWN = 7       // От сервера всем: "завершение работы"
} MsgType;

typedef struct {
    MsgType type;
    ClientRole role;
    int id;
    double moisture;
    char text[256]; // Для отправки статуса наблюдателям
} Packet;

#endif