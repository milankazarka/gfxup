# AGENTS.md

Quick reference for AI agents and IDEs working with `gfxup`.

## Build & Install

```sh
./configure
make
make install   # optional; installs `up` and `gfxup-mcp` to /usr/local/bin
```

Dependencies: SDL2, SDL2_net, and SDL2_ttf development packages.

## Running

1. Start the renderer window:
   ```sh
   ./up 800x480
   ```
   Listens on UDP port `50000` (localhost by default).

2. Connect via the C stdio MCP server (`gfxup-mcp`):
   ```json
   {
     "mcpServers": {
       "gfxup": {
         "command": "gfxup-mcp"
       }
     }
   }
   ```
   Optional env vars: `GFXUP_HOST` (default `127.0.0.1`), `GFXUP_PORT` (default `50000`).

## Drawing Model & Conventions

- **Coordinate system:** Top-left origin `(0, 0)`, logical units match `WIDTHxHEIGHT`.
- **Colors:** RGBA integers `0–255` (default `255, 255, 255, 255`).
- **Persistence:** Commands persist on screen until cleared with `clear` (`ALL`, `PRIMITIVES`, `TEXTS`, or `IMAGES`).
- **Layer order (back to front):** Images → Pixels → Lines → Rectangles → Circles → Text.
- **HiDPI & caching:** `up` renders text at native display pixel density and caches text textures until cleared.
- **Image/video streaming:** Keep each `IMG_CHUNK` UDP packet under ~8 KB (macOS default `maxdgram` is 9,216 bytes).

## MCP Tools

- `clear` (`scope`: `ALL` | `PRIMITIVES` | `TEXTS` | `IMAGES`)
- `draw_text` (`x`, `y`, `text`, `r`, `g`, `b`, `a`)
- `draw_line` (`x1`, `y1`, `x2`, `y2`, `r`, `g`, `b`, `a`, optional `thickness`)
- `draw_tri` (`x1`, `y1`, `x2`, `y2`, `x3`, `y3`, `r`, `g`, `b`, `a`)
- `draw_rect` (`x`, `y`, `width`, `height`, `filled`, `r`, `g`, `b`, `a`)
- `draw_circle` (`cx`, `cy`, `radius`, `filled`, `r`, `g`, `b`, `a`)
- `draw_pixel` (`x`, `y`, `r`, `g`, `b`, `a`)
- `plot_line` (`x`, `y`, `width`, `height`, `values`, optional `title`, `thickness`, `r`, `g`, `b`, `a`)
- `plot_bar` (`x`, `y`, `width`, `height`, `values`, optional `title`, `r`, `g`, `b`, `a`)
- `img_begin` (`id`, `width`, `height`, `x`, `y`)
- `img_chunk` (`id`, `x`, `y`, `width`, `height`, `hexdata`)
- `img_clear` (`id`)
- `send_raw` (`command`)
- `draw_batch` (`commands`: newline-separated raw commands; pair with `BEGIN_FRAME` / `END_FRAME` for flicker-free updates)

## Key Files

- `up.c` — SDL2/SDL2_net/SDL2_ttf UDP renderer
- `mcp_server.c` — zero-dependency C stdio MCP server (`gfxup-mcp`)
- `font_data.h` — embedded Liberation Sans font (OFL-1.1)
- `configure` / `Makefile.in` — portable POSIX build system
