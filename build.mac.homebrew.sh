# this is pretty much only for a Homebrew Mac environment

#!/bin/bash
gcc up.c -o up $(sdl2-config --cflags --libs) -lSDL2_net -lSDL2_ttf -I/opt/homebrew/include -L/opt/homebrew/lib
