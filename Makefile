CC = gcc
CFLAGS = -std=c89 -O2 -Wall -Wextra

OBJS = main.o codec.o crypt.o sfx_stub.o

all: lzark.exe

lzark.exe: $(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS)

main.o: main.c codec.h crypt.h sfx_stub.h
codec.o: codec.c codec.h
crypt.o: crypt.c crypt.h
sfx_stub.o: sfx_stub.c sfx_stub.h

clean:
	@echo clean

.PHONY: all clean
