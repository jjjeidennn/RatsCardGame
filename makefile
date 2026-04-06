CC = gcc
CFLAGS = -Wall -Wextra -pedantic -std=gnu99 -I/local/courses/csse2310/include -pthread -g
LDFLAGS = -L/local/courses/csse2310/lib -lcsse2310a4 -pthread

.PHONY: all
all: ratsserver ratsclient

ratsserver: ratsserver.o ratsgame.o
	$(CC) $(CFLAGS) $^ -o $@ $(LDFLAGS)

ratsclient: ratsclient.o ratsgame.o
	$(CC) $(CFLAGS) $^ -o $@ $(LDFLAGS)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f ratsserver ratsclient*.o

