#!/usr/bin/env python3
"""
breakout.py — Playable Breakout demo client for gfxup (UDP port 50000).

Controls:
  Left / Right arrows or A / D  — move paddle
  Mouse click                   — jump paddle to cursor X
  Escape                        — quit
"""

import socket
import time

sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
sock.settimeout(0.015)
ADDR = ("127.0.0.1", 50000)


def send(cmd: str) -> None:
    sock.sendto(cmd.encode("utf-8"), ADDR)


def poll_events():
    send("POLL_EVENTS")
    try:
        data, _ = sock.recvfrom(8192)
        txt = data.decode("utf-8", errors="ignore").strip()
        if not txt or txt == "NONE":
            return []
        return txt.splitlines()
    except socket.timeout:
        return []


def main() -> None:
    px, pw, py, ph = 340, 120, 442, 16
    bx, by, bdx, bdy = 400.0, 320.0, 4.6, -4.6
    br = 8
    score = 0
    held = set()

    colors = [(232, 86, 96), (246, 148, 68), (244, 194, 62), (98, 212, 128), (62, 188, 178)]
    bricks = []
    for row in range(5):
        for col in range(10):
            bricks.append([48 + col * 71, 64 + row * 28, 65, 22, colors[row], True])

    running = True
    while running:
        for ev in poll_events():
            if ev.startswith("KEY_DOWN "):
                k = ev[9:]
                held.add(k)
                if k == "Escape":
                    running = False
            elif ev.startswith("KEY_UP "):
                held.discard(ev[7:])
            elif ev.startswith("MOUSE_DOWN "):
                parts = ev.split()
                if len(parts) >= 4:
                    px = max(12, min(800 - 12 - pw, int(parts[2]) - pw // 2))

        if "Left" in held or "A" in held:
            px = max(12, px - 10)
        if "Right" in held or "D" in held:
            px = min(800 - 12 - pw, px + 10)

        bx += bdx
        by += bdy
        if bx - br <= 12 or bx + br >= 788:
            bdx = -bdx
        if by - br <= 44:
            bdy = -bdy
        if by + br >= py and by - br <= py + ph and px <= bx <= px + pw and bdy > 0:
            bdy = -abs(bdy)
            offset = (bx - (px + pw / 2)) / (pw / 2)
            bdx = offset * 6.0
        if by > 490:
            bx, by, bdx, bdy = 400.0, 320.0, 4.6, -4.6

        for brk in bricks:
            if brk[5]:
                x, y, w, h, _, _ = brk
                if bx + br > x and bx - br < x + w and by + br > y and by - br < y + h:
                    brk[5] = False
                    bdy = -bdy
                    score += 10
                    break

        send("BEGIN_FRAME")
        send("CLEAR ALL")
        send("RECT 0 0 800 480 1 42 34 62 255")
        send("RECT 0 0 800 40 1 28 22 42 255")
        send(f'TEXT 18 10 "GFXUP BREAKOUT   SCORE: {score}" 255 232 132 255')
        send('TEXT 470 10 "Left/Right or A/D | Esc" 180 200 230 255')

        for x, y, w, h, (r, g, b), alive in bricks:
            if alive:
                send(f"RRECT {x} {y} {w} {h} 4 1 {r} {g} {b} 255")

        send(f"RRECT {px} {py} {pw} {ph} 7 1 246 240 224 255")
        send(f"CIRCLE {int(bx)} {int(by)} {br} 1 255 224 102 255")
        send("END_FRAME")
        time.sleep(0.016)


if __name__ == "__main__":
    main()
