CC = gcc
CFLAGS = -O2 -Wall -Wextra -std=c11
LDFLAGS = -lraylib -lGL -lm -lpthread -ldl -lrt -lX11

pogo_painter: main.c
	$(CC) $(CFLAGS) main.c -o pogo_paint $(LDFLAGS)

clean:
	rm -f pogo_painter

.PHONY: clean
