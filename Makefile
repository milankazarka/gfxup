CC         = cc
PREFIX     = /usr/local
BINDIR     = /usr/local/bin
DESTDIR    =

CFLAGS     = -O2 -Wall -Wextra
LDFLAGS    = 
UP_CFLAGS  = -O2 -Wall -Wextra -I/opt/homebrew/include/SDL2 -D_THREAD_SAFE  -I/opt/homebrew/include
UP_LDFLAGS =   -L/opt/homebrew/lib
UP_LIBS    = -L/opt/homebrew/lib -lSDL2 -lSDL2_net -lSDL2_ttf -lm

TARGETS    = up gfxup-mcp

.PHONY: all install uninstall clean

all: $(TARGETS)

up: up.c font_data.h
	$(CC) $(UP_CFLAGS) up.c -o up $(UP_LDFLAGS) $(UP_LIBS)

gfxup-mcp: mcp_server.c
	$(CC) $(CFLAGS) mcp_server.c -o gfxup-mcp $(LDFLAGS)

install: all
	install -d "$(DESTDIR)$(BINDIR)"
	install -m 755 up "$(DESTDIR)$(BINDIR)/up"
	install -m 755 gfxup-mcp "$(DESTDIR)$(BINDIR)/gfxup-mcp"

uninstall:
	rm -f "$(DESTDIR)$(BINDIR)/up" "$(DESTDIR)$(BINDIR)/gfxup-mcp"

clean:
	rm -f $(TARGETS)
