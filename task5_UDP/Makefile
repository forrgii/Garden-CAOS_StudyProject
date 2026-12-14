# Makefile для ИДЗ №5 (UDP, «Умные цветы»)
CC     = gcc
CFLAGS = -Wall -Wextra -O2 -std=gnu11
LDFLAGS =

all: server client

server: server.c common.h
	$(CC) $(CFLAGS) -o $@ server.c $(LDFLAGS)

client: client.c common.h
	$(CC) $(CFLAGS) -o $@ client.c $(LDFLAGS)

clean:
	rm -f server client

.PHONY: all clean