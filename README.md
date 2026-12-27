# gfxup

**gfxup** is a lightweight network graphics renderer designed to quickly visualize data from any program, on any machine.

The idea behind gfxup is simple:

> If a program can send a UDP packet, it can draw graphics.

Instead of building a full graphics stack, UI framework, or visualization system into your application, you can send simple drawing commands to a gfxup renderer and instantly display visual output.

gfxup is intended for **data visualization, debugging, monitoring, and experimentation** — not for building full user interfaces.

---

# Why gfxup?

Many programs occasionally need visual output:

- visualizing algorithm behavior
- plotting sensor data
- debugging spatial logic
- showing simulation state
- displaying results from scripts
- rendering experimental graphics
- observing real-time systems

But integrating a graphics stack into an application can be heavy:

- window management
- rendering APIs
- event loops
- dependencies
- platform differences

gfxup removes that complexity.

Your program simply sends commands like:

```
TEXT 100 50 "Hello world" 255 255 255 255
LINE 10 10 200 200 255 0 0 255
RECT 100 100 200 80 1 0 255 0 255
CIRCLE 400 240 60 0 255 255 0 255
```

and the renderer displays them.

---

# Philosophy

gfxup follows a few core principles.

## 1. Visualization should be easy

A program should not need a large graphics framework just to show some data.

gfxup allows programs to produce visual output with minimal effort.

## 2. Programs should stay focused on their job

Applications should focus on computation, logic, and data processing — not graphics plumbing.

gfxup provides a **separate visualization layer**.

## 3. Graphics output should be decoupled

gfxup separates the producer of data from the renderer.

```
producer (your program)
      ↓
gfxup protocol
      ↓
renderer
```

This means visual output can be displayed:

- locally
- on another machine
- on a dedicated display device
- on embedded systems

## 4. Simple protocols scale surprisingly far

gfxup intentionally uses a **very small command set**.

Even simple primitives can visualize complex systems when combined creatively.

---

# What gfxup is NOT

gfxup is **not intended to replace UI frameworks**.

It is **not designed for building applications with buttons, menus, widgets, or interaction-heavy interfaces**.

Instead, it is meant for:

- quick visualization
- graphical debugging
- data display
- experiments
- monitoring
- lightweight graphics output

If you need a full UI toolkit, you should use one.

gfxup is the tool you reach for when you just want to **see something**.

---

# Architecture

gfxup consists of a small SDL-based renderer that listens for drawing commands over the network.

```
your program
    ↓
gfxup protocol
    ↓
UDP packets
    ↓
gfxup renderer
    ↓
SDL window
```

The renderer interprets commands and redraws the screen every frame.

Supported primitives include:

- text
- pixels
- lines
- rectangles
- circles
- images

Commands can be persistent, allowing programs to update only the parts that change.

---

# Build & Install

gfxup uses a portable `./configure`, `make`, `make install` build system (Linux, FreeBSD, macOS).

Dependencies: SDL2, SDL2_net, and SDL2_ttf development packages.

```sh
./configure
make
make install
```

Options:
- `./configure --prefix=/path` — change install prefix (default `/usr/local`)
- `make uninstall` — remove installed binaries (`up` and `gfxup-mcp`)
- `make clean` — remove built binaries

---

# MCP Server

`gfxup-mcp` is a zero-dependency C stdio MCP server that exposes gfxup's UDP drawing commands as MCP tools:
- Primitives: `clear`, `draw_text`, `draw_line` (optional `thickness`), `draw_rect`, `draw_circle`, `draw_tri`, `draw_pixel`
- Charts: `plot_line`, `plot_bar` (auto-scaled with gridlines, tick labels, and title)
- Images / video streams: `img_begin`, `img_chunk`, `img_clear` (keep each UDP chunk under ~8 KB for macOS compatibility; e.g. 4 rows of 160px RGBA hex = 5,120 bytes)
- Batching & raw: `send_raw`, `draw_batch` (newline-separated commands)

For flicker-free multi-command updates, wrap commands between `BEGIN_FRAME` and `END_FRAME`. Text textures are cached automatically for smooth chart and dashboard rendering.

Optional environment variables:
- `GFXUP_HOST` (default `127.0.0.1`)
- `GFXUP_PORT` (default `50000`)

Example MCP client configuration:

```json
{
  "mcpServers": {
    "gfxup": {
      "command": "gfxup-mcp"
    }
  }
}
```

---

# Example

Start the renderer:

```
./up 800x480
```

Send commands from Python:

```python
import socket

sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
sock.sendto(b'TEXT 100 100 "Hello gfxup" 255 255 255 255', ("127.0.0.1", 50000))
```

The text immediately appears in the renderer window.

---

# Use Cases

gfxup works well for:

- robotics visualization
- algorithm debugging
- simulation output
- sensor monitoring
- embedded system dashboards
- quick graphical experiments
- remote visualization
- educational tools
- research prototypes

If your program generates data that would be easier to understand visually, gfxup can help.

---

# Design Goals

gfxup aims to be:

- simple
- lightweight
- easy to integrate
- portable
- dependency minimal
- useful for experimentation

It should be possible to add gfxup output to a program in **minutes**, not hours.

---

# Status

gfxup is currently an experimental project and under active development.

The goal is to keep the system small, understandable, and easy to extend.

---

# License

gfxup is released under the **MIT License**. See [LICENSE](LICENSE) for details.

The embedded font (`font_data.h`, Liberation Sans) is licensed under the SIL Open Font License 1.1 (OFL-1.1). See [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md).

---

# Author

Milan Kazarka  
milan.kazarka.office@gmail.com
