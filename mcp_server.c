/*
 * mcp_server.c — Zero-dependency C stdio MCP server for gfxup (UDP port 50000)
 *
 * Copyright (c) 2026 Milan Kazarka <milan.kazarka.office@gmail.com>
 *
 * Licensed under the MIT License. See LICENSE for details.
 *
 * Implements JSON-RPC 2.0 over stdin/stdout with tools matching gfxup's ASCII
 * UDP drawing protocol.
 *
 * Environment variables:
 *   GFXUP_HOST  Target renderer host (default: 127.0.0.1)
 *   GFXUP_PORT  Target renderer UDP port (default: 50000)
 */

#include <arpa/inet.h>
#include <ctype.h>
#include <netinet/in.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#define MAX_LINE 131072
#define MAX_CMD  65535

static int g_sock = -1;
static struct sockaddr_in g_addr;
static char g_host[64] = "127.0.0.1";
static int g_port = 50000;

/* ========================= UDP HELPER ========================= */

static int send_udp(const char *cmd) {
    size_t len = strlen(cmd);
    if (len >= MAX_CMD) len = MAX_CMD - 1;
    ssize_t sent = sendto(g_sock, cmd, len, 0,
                          (struct sockaddr *)&g_addr, sizeof(g_addr));
    return (sent >= 0) ? 0 : -1;
}

/* ========================= MINIMAL JSON HELPERS ========================= */

static const char *skip_ws(const char *p) {
    while (*p && isspace((unsigned char)*p)) p++;
    return p;
}

static const char *find_key_value(const char *json, const char *key) {
    char pattern[128];
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    const char *p = json;
    while ((p = strstr(p, pattern)) != NULL) {
        p += strlen(pattern);
        p = skip_ws(p);
        if (*p == ':') {
            return skip_ws(p + 1);
        }
    }
    return NULL;
}

static bool json_get_int(const char *json, const char *key, int *out) {
    const char *v = find_key_value(json, key);
    if (!v) return false;
    if (*v == '-' || isdigit((unsigned char)*v)) {
        *out = (int)strtol(v, NULL, 10);
        return true;
    }
    return false;
}

static bool json_get_bool(const char *json, const char *key, bool *out) {
    const char *v = find_key_value(json, key);
    if (!v) return false;
    if (strncmp(v, "true", 4) == 0) { *out = true; return true; }
    if (strncmp(v, "false", 5) == 0) { *out = false; return true; }
    return false;
}

static bool json_get_string(const char *json, const char *key, char *out, size_t max_len) {
    const char *v = find_key_value(json, key);
    if (!v || *v != '"') return false;
    v++;
    size_t i = 0;
    while (*v && *v != '"' && i + 1 < max_len) {
        if (*v == '\\' && *(v + 1)) {
            v++;
            if (*v == 'n') out[i++] = '\n';
            else if (*v == 't') out[i++] = '\t';
            else if (*v == 'r') out[i++] = '\r';
            else out[i++] = *v;
            v++;
        } else {
            out[i++] = *v++;
        }
    }
    out[i] = '\0';
    return true;
}

static bool json_get_double_array(const char *json, const char *key,
                                  double *out, int max_count, int *out_count) {
    const char *v = find_key_value(json, key);
    if (!v || *v != '[') return false;
    v++;
    int n = 0;
    while (*v && n < max_count) {
        v = skip_ws(v);
        if (*v == ']') break;
        char *end = NULL;
        double val = strtod(v, &end);
        if (end == v) break;
        out[n++] = val;
        v = skip_ws(end);
        if (*v == ',') v++;
    }
    *out_count = n;
    return n > 0;
}

static bool json_get_id_raw(const char *json, char *out, size_t max_len) {
    const char *v = find_key_value(json, "id");
    if (!v) return false;
    size_t i = 0;
    if (*v == '"') {
        out[i++] = *v++;
        while (*v && *v != '"' && i + 2 < max_len) {
            if (*v == '\\' && *(v + 1)) {
                out[i++] = *v++;
            }
            out[i++] = *v++;
        }
        if (*v == '"') out[i++] = *v++;
    } else {
        while (*v && *v != ',' && *v != '}' && !isspace((unsigned char)*v) && i + 1 < max_len) {
            out[i++] = *v++;
        }
    }
    out[i] = '\0';
    return i > 0;
}

static void json_escape_print(const char *s) {
    for (; *s; s++) {
        if (*s == '"') fputs("\\\"", stdout);
        else if (*s == '\\') fputs("\\\\", stdout);
        else if (*s == '\n') fputs("\\n", stdout);
        else if (*s == '\r') fputs("\\r", stdout);
        else if (*s == '\t') fputs("\\t", stdout);
        else fputc(*s, stdout);
    }
}

static void reply_tool_result(const char *id_raw, const char *text, bool is_error) {
    printf("{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{\"content\":[{\"type\":\"text\",\"text\":\"",
           id_raw);
    json_escape_print(text);
    printf("\"}],\"isError\":%s}}\n", is_error ? "true" : "false");
    fflush(stdout);
}

/* ========================= TOOLS LIST ========================= */

static const char *TOOLS_LIST_JSON =
    "{\"tools\":["
    "{\"name\":\"clear\",\"description\":\"Clear elements from the gfxup canvas.\","
    "\"inputSchema\":{\"type\":\"object\",\"properties\":{\"scope\":{\"type\":\"string\","
    "\"enum\":[\"ALL\",\"PRIMITIVES\",\"TEXTS\",\"IMAGES\"],\"default\":\"ALL\"}}}},"
    "{\"name\":\"draw_text\",\"description\":\"Draw a persistent UTF-8 text label.\","
    "\"inputSchema\":{\"type\":\"object\",\"required\":[\"x\",\"y\",\"text\"],\"properties\":{"
    "\"x\":{\"type\":\"integer\"},\"y\":{\"type\":\"integer\"},\"text\":{\"type\":\"string\"},"
    "\"r\":{\"type\":\"integer\",\"default\":255},\"g\":{\"type\":\"integer\",\"default\":255},"
    "\"b\":{\"type\":\"integer\",\"default\":255},\"a\":{\"type\":\"integer\",\"default\":255}}}},"
    "{\"name\":\"draw_line\",\"description\":\"Draw a line segment.\","
    "\"inputSchema\":{\"type\":\"object\",\"required\":[\"x1\",\"y1\",\"x2\",\"y2\"],\"properties\":{"
    "\"x1\":{\"type\":\"integer\"},\"y1\":{\"type\":\"integer\"},"
    "\"x2\":{\"type\":\"integer\"},\"y2\":{\"type\":\"integer\"},"
    "\"r\":{\"type\":\"integer\",\"default\":255},\"g\":{\"type\":\"integer\",\"default\":255},"
    "\"b\":{\"type\":\"integer\",\"default\":255},\"a\":{\"type\":\"integer\",\"default\":255}}}},"
    "{\"name\":\"draw_rect\",\"description\":\"Draw a rectangle (outlined or filled).\","
    "\"inputSchema\":{\"type\":\"object\",\"required\":[\"x\",\"y\",\"width\",\"height\"],\"properties\":{"
    "\"x\":{\"type\":\"integer\"},\"y\":{\"type\":\"integer\"},"
    "\"width\":{\"type\":\"integer\"},\"height\":{\"type\":\"integer\"},"
    "\"filled\":{\"type\":\"boolean\",\"default\":false},"
    "\"r\":{\"type\":\"integer\",\"default\":255},\"g\":{\"type\":\"integer\",\"default\":255},"
    "\"b\":{\"type\":\"integer\",\"default\":255},\"a\":{\"type\":\"integer\",\"default\":255}}}},"
    "{\"name\":\"draw_circle\",\"description\":\"Draw a circle (outlined or filled).\","
    "\"inputSchema\":{\"type\":\"object\",\"required\":[\"cx\",\"cy\",\"radius\"],\"properties\":{"
    "\"cx\":{\"type\":\"integer\"},\"cy\":{\"type\":\"integer\"},\"radius\":{\"type\":\"integer\"},"
    "\"filled\":{\"type\":\"boolean\",\"default\":false},"
    "\"r\":{\"type\":\"integer\",\"default\":255},\"g\":{\"type\":\"integer\",\"default\":255},"
    "\"b\":{\"type\":\"integer\",\"default\":255},\"a\":{\"type\":\"integer\",\"default\":255}}}},"
    "{\"name\":\"draw_pixel\",\"description\":\"Draw a single pixel.\","
    "\"inputSchema\":{\"type\":\"object\",\"required\":[\"x\",\"y\"],\"properties\":{"
    "\"x\":{\"type\":\"integer\"},\"y\":{\"type\":\"integer\"},"
    "\"r\":{\"type\":\"integer\",\"default\":255},\"g\":{\"type\":\"integer\",\"default\":255},"
    "\"b\":{\"type\":\"integer\",\"default\":255},\"a\":{\"type\":\"integer\",\"default\":255}}}},"
    "{\"name\":\"img_begin\",\"description\":\"Initialize a streaming RGBA image slot.\","
    "\"inputSchema\":{\"type\":\"object\",\"required\":[\"id\",\"width\",\"height\"],\"properties\":{"
    "\"id\":{\"type\":\"integer\"},\"width\":{\"type\":\"integer\"},\"height\":{\"type\":\"integer\"},"
    "\"x\":{\"type\":\"integer\",\"default\":0},\"y\":{\"type\":\"integer\",\"default\":0}}}},"
    "{\"name\":\"img_chunk\",\"description\":\"Send RGBA hex pixels to an image slot.\","
    "\"inputSchema\":{\"type\":\"object\",\"required\":[\"id\",\"x\",\"y\",\"width\",\"height\",\"hexdata\"],\"properties\":{"
    "\"id\":{\"type\":\"integer\"},\"x\":{\"type\":\"integer\"},\"y\":{\"type\":\"integer\"},"
    "\"width\":{\"type\":\"integer\"},\"height\":{\"type\":\"integer\"},\"hexdata\":{\"type\":\"string\"}}}},"
    "{\"name\":\"img_clear\",\"description\":\"Remove an image slot.\","
    "\"inputSchema\":{\"type\":\"object\",\"required\":[\"id\"],\"properties\":{\"id\":{\"type\":\"integer\"}}}},"
    "{\"name\":\"send_raw\",\"description\":\"Send a raw gfxup ASCII UDP command.\","
    "\"inputSchema\":{\"type\":\"object\",\"required\":[\"command\"],\"properties\":{\"command\":{\"type\":\"string\"}}}},"
    "{\"name\":\"draw_batch\",\"description\":\"Send multiple raw gfxup ASCII UDP commands in one call (newline-separated).\","
    "\"inputSchema\":{\"type\":\"object\",\"required\":[\"commands\"],\"properties\":{\"commands\":{\"type\":\"string\","
    "\"description\":\"Newline-separated gfxup commands (e.g. CLEAR ALL\\nLINE 0 0 100 100 255 0 0 255).\"}}}},"
    "{\"name\":\"draw_tri\",\"description\":\"Draw a filled triangle.\","
    "\"inputSchema\":{\"type\":\"object\",\"required\":[\"x1\",\"y1\",\"x2\",\"y2\",\"x3\",\"y3\"],\"properties\":{"
    "\"x1\":{\"type\":\"integer\"},\"y1\":{\"type\":\"integer\"},"
    "\"x2\":{\"type\":\"integer\"},\"y2\":{\"type\":\"integer\"},"
    "\"x3\":{\"type\":\"integer\"},\"y3\":{\"type\":\"integer\"},"
    "\"r\":{\"type\":\"integer\",\"default\":255},\"g\":{\"type\":\"integer\",\"default\":255},"
    "\"b\":{\"type\":\"integer\",\"default\":255},\"a\":{\"type\":\"integer\",\"default\":255}}}},"
    "{\"name\":\"plot_line\",\"description\":\"Plot an auto-scaled line chart with grid, border, and axis labels.\","
    "\"inputSchema\":{\"type\":\"object\",\"required\":[\"x\",\"y\",\"width\",\"height\",\"values\"],\"properties\":{"
    "\"x\":{\"type\":\"integer\"},\"y\":{\"type\":\"integer\"},"
    "\"width\":{\"type\":\"integer\"},\"height\":{\"type\":\"integer\"},"
    "\"values\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}},"
    "\"title\":{\"type\":\"string\"},\"thickness\":{\"type\":\"integer\",\"default\":2},"
    "\"r\":{\"type\":\"integer\",\"default\":80},\"g\":{\"type\":\"integer\",\"default\":200},"
    "\"b\":{\"type\":\"integer\",\"default\":255},\"a\":{\"type\":\"integer\",\"default\":255}}}},"
    "{\"name\":\"plot_bar\",\"description\":\"Plot an auto-scaled bar chart / histogram with grid and labels.\","
    "\"inputSchema\":{\"type\":\"object\",\"required\":[\"x\",\"y\",\"width\",\"height\",\"values\"],\"properties\":{"
    "\"x\":{\"type\":\"integer\"},\"y\":{\"type\":\"integer\"},"
    "\"width\":{\"type\":\"integer\"},\"height\":{\"type\":\"integer\"},"
    "\"values\":{\"type\":\"array\",\"items\":{\"type\":\"number\"}},"
    "\"title\":{\"type\":\"string\"},"
    "\"r\":{\"type\":\"integer\",\"default\":60},\"g\":{\"type\":\"integer\",\"default\":210},"
    "\"b\":{\"type\":\"integer\",\"default\":140},\"a\":{\"type\":\"integer\",\"default\":230}}}},"
    "{\"name\":\"draw_rrect\",\"description\":\"Draw a rounded rectangle.\","
    "\"inputSchema\":{\"type\":\"object\",\"required\":[\"x\",\"y\",\"width\",\"height\",\"radius\"],\"properties\":{"
    "\"x\":{\"type\":\"integer\"},\"y\":{\"type\":\"integer\"},"
    "\"width\":{\"type\":\"integer\"},\"height\":{\"type\":\"integer\"},"
    "\"radius\":{\"type\":\"integer\"},\"filled\":{\"type\":\"boolean\",\"default\":true},"
    "\"r\":{\"type\":\"integer\",\"default\":255},\"g\":{\"type\":\"integer\",\"default\":255},"
    "\"b\":{\"type\":\"integer\",\"default\":255},\"a\":{\"type\":\"integer\",\"default\":255}}}},"
    "{\"name\":\"screenshot\",\"description\":\"Save the current rendered pixel buffer to a BMP file for visual inspection.\","
    "\"inputSchema\":{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\",\"default\":\"gfxup_screenshot.bmp\"}}}},"
    "{\"name\":\"get_events\",\"description\":\"Poll and drain queued keyboard and mouse input events from up.\","
    "\"inputSchema\":{\"type\":\"object\",\"properties\":{}}}"
    "]}";

/* ========================= TOOL DISPATCH ========================= */

static void handle_tool_call(const char *id_raw, const char *line) {
    const char *params = find_key_value(line, "params");
    if (!params) {
        reply_tool_result(id_raw, "Missing params", true);
        return;
    }

    char name[64] = {0};
    if (!json_get_string(params, "name", name, sizeof(name))) {
        reply_tool_result(id_raw, "Missing tool name", true);
        return;
    }

    const char *args = find_key_value(params, "arguments");
    if (!args) args = "{}";

    int r = 255, g = 255, b = 255, a = 255;
    json_get_int(args, "r", &r);
    json_get_int(args, "g", &g);
    json_get_int(args, "b", &b);
    json_get_int(args, "a", &a);

    static char cmd[MAX_CMD];
    cmd[0] = '\0';

    if (strcmp(name, "clear") == 0) {
        char scope[32] = "ALL";
        json_get_string(args, "scope", scope, sizeof(scope));
        snprintf(cmd, sizeof(cmd), "CLEAR %s", scope);
    } else if (strcmp(name, "draw_text") == 0) {
        int x = 0, y = 0;
        char text[512] = {0};
        if (!json_get_int(args, "x", &x) || !json_get_int(args, "y", &y) ||
            !json_get_string(args, "text", text, sizeof(text))) {
            reply_tool_result(id_raw, "draw_text requires x, y, text", true);
            return;
        }
        for (char *c = text; *c; c++) {
            if (*c == '"') *c = '\'';
        }
        snprintf(cmd, sizeof(cmd), "TEXT %d %d \"%s\" %d %d %d %d", x, y, text, r, g, b, a);
    } else if (strcmp(name, "draw_line") == 0) {
        int x1 = 0, y1 = 0, x2 = 0, y2 = 0, thickness = 1;
        if (!json_get_int(args, "x1", &x1) || !json_get_int(args, "y1", &y1) ||
            !json_get_int(args, "x2", &x2) || !json_get_int(args, "y2", &y2)) {
            reply_tool_result(id_raw, "draw_line requires x1, y1, x2, y2", true);
            return;
        }
        json_get_int(args, "thickness", &thickness);
        if (thickness > 1) {
            snprintf(cmd, sizeof(cmd), "LINE %d %d %d %d %d %d %d %d %d",
                     x1, y1, x2, y2, r, g, b, a, thickness);
        } else {
            snprintf(cmd, sizeof(cmd), "LINE %d %d %d %d %d %d %d %d",
                     x1, y1, x2, y2, r, g, b, a);
        }
    } else if (strcmp(name, "draw_rrect") == 0) {
        int x = 0, y = 0, w = 0, h = 0, radius = 8;
        bool filled = true;
        if (!json_get_int(args, "x", &x) || !json_get_int(args, "y", &y) ||
            !json_get_int(args, "width", &w) || !json_get_int(args, "height", &h) ||
            !json_get_int(args, "radius", &radius)) {
            reply_tool_result(id_raw, "draw_rrect requires x, y, width, height, radius", true);
            return;
        }
        json_get_bool(args, "filled", &filled);
        snprintf(cmd, sizeof(cmd), "RRECT %d %d %d %d %d %d %d %d %d %d",
                 x, y, w, h, radius, filled ? 1 : 0, r, g, b, a);
    } else if (strcmp(name, "screenshot") == 0) {
        char path[512] = "gfxup_screenshot.bmp";
        json_get_string(args, "path", path, sizeof(path));
        snprintf(cmd, sizeof(cmd), "SCREENSHOT \"%s\"", path);
    } else if (strcmp(name, "get_events") == 0) {
        if (send_udp("POLL_EVENTS") != 0) {
            reply_tool_result(id_raw, "Failed to send POLL_EVENTS", true);
            return;
        }
        struct timeval tv = {0, 80000};
        setsockopt(g_sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        static char evbuf[8192];
        ssize_t n = recvfrom(g_sock, evbuf, sizeof(evbuf) - 1, 0, NULL, NULL);
        if (n <= 0) {
            reply_tool_result(id_raw, "NONE", false);
        } else {
            evbuf[n] = '\0';
            reply_tool_result(id_raw, evbuf, false);
        }
        return;
    } else if (strcmp(name, "draw_tri") == 0) {
        int x1 = 0, y1 = 0, x2 = 0, y2 = 0, x3 = 0, y3 = 0;
        if (!json_get_int(args, "x1", &x1) || !json_get_int(args, "y1", &y1) ||
            !json_get_int(args, "x2", &x2) || !json_get_int(args, "y2", &y2) ||
            !json_get_int(args, "x3", &x3) || !json_get_int(args, "y3", &y3)) {
            reply_tool_result(id_raw, "draw_tri requires x1, y1, x2, y2, x3, y3", true);
            return;
        }
        snprintf(cmd, sizeof(cmd), "TRI %d %d %d %d %d %d %d %d %d %d",
                 x1, y1, x2, y2, x3, y3, r, g, b, a);
    } else if (strcmp(name, "plot_line") == 0 || strcmp(name, "plot_bar") == 0) {
        int px = 0, py = 0, pw = 0, ph = 0, thickness = 2;
        static double vals[1024];
        int n = 0;
        if (!json_get_int(args, "x", &px) || !json_get_int(args, "y", &py) ||
            !json_get_int(args, "width", &pw) || !json_get_int(args, "height", &ph) ||
            !json_get_double_array(args, "values", vals, 1024, &n)) {
            reply_tool_result(id_raw, "plot requires x, y, width, height, values", true);
            return;
        }
        json_get_int(args, "thickness", &thickness);
        char title[128] = {0};
        json_get_string(args, "title", title, sizeof(title));

        double vmin = vals[0], vmax = vals[0];
        for (int i = 1; i < n; i++) {
            if (vals[i] < vmin) vmin = vals[i];
            if (vals[i] > vmax) vmax = vals[i];
        }
        if (strcmp(name, "plot_bar") == 0 && vmin > 0) vmin = 0;
        double span = vmax - vmin;
        if (span < 1e-9) span = 1.0;

        int pad_l = 52, pad_r = 12, pad_t = title[0] ? 28 : 10, pad_b = 14;
        int gx = px + pad_l, gy = py + pad_t;
        int gw = pw - pad_l - pad_r, gh = ph - pad_t - pad_b;
        if (gw < 10) gw = 10;
        if (gh < 10) gh = 10;

        char buf[256];
        snprintf(buf, sizeof(buf), "RECT %d %d %d %d 0 70 85 110 255", gx, gy, gw, gh);
        send_udp(buf);
        if (title[0]) {
            snprintf(buf, sizeof(buf), "TEXT %d %d \"%s\" 255 255 255 255", gx, py + 4, title);
            send_udp(buf);
        }
        for (int i = 0; i <= 4; i++) {
            double v = vmin + span * (double)i / 4.0;
            int ly = gy + gh - (int)((double)i / 4.0 * gh);
            snprintf(buf, sizeof(buf), "LINE %d %d %d %d 40 50 65 255", gx, ly, gx + gw, ly);
            send_udp(buf);
            snprintf(buf, sizeof(buf), "TEXT %d %d \"%.1f\" 140 160 185 255", px + 2, ly - 8, v);
            send_udp(buf);
        }

        if (strcmp(name, "plot_line") == 0 && n >= 2) {
            int prev_x = 0, prev_y = 0;
            for (int i = 0; i < n; i++) {
                int sx = gx + (int)((double)i / (double)(n - 1) * gw);
                int sy = gy + gh - (int)((vals[i] - vmin) / span * gh);
                if (i > 0) {
                    snprintf(buf, sizeof(buf), "LINE %d %d %d %d %d %d %d %d %d",
                             prev_x, prev_y, sx, sy, r, g, b, a, thickness > 0 ? thickness : 2);
                    send_udp(buf);
                }
                prev_x = sx; prev_y = sy;
            }
        } else if (strcmp(name, "plot_bar") == 0) {
            int slot = gw / (n > 0 ? n : 1);
            int bw = slot > 4 ? slot - 4 : slot;
            if (bw < 1) bw = 1;
            int base_y = gy + gh - (int)((0.0 - vmin) / span * gh);
            if (base_y > gy + gh) base_y = gy + gh;
            if (base_y < gy) base_y = gy;
            for (int i = 0; i < n; i++) {
                int bx = gx + i * slot + (slot - bw) / 2;
                int by = gy + gh - (int)((vals[i] - vmin) / span * gh);
                int top = by < base_y ? by : base_y;
                int bh = abs(base_y - by);
                if (bh < 2) bh = 2;
                snprintf(buf, sizeof(buf), "RECT %d %d %d %d 1 %d %d %d %d",
                         bx, top, bw, bh, r, g, b, a);
                send_udp(buf);
            }
        }

        snprintf(buf, sizeof(buf), "Plotted %d points via %s", n, name);
        reply_tool_result(id_raw, buf, false);
        return;
    } else if (strcmp(name, "draw_rect") == 0) {
        int x = 0, y = 0, w = 0, h = 0;
        bool filled = false;
        if (!json_get_int(args, "x", &x) || !json_get_int(args, "y", &y) ||
            !json_get_int(args, "width", &w) || !json_get_int(args, "height", &h)) {
            reply_tool_result(id_raw, "draw_rect requires x, y, width, height", true);
            return;
        }
        json_get_bool(args, "filled", &filled);
        snprintf(cmd, sizeof(cmd), "RECT %d %d %d %d %d %d %d %d %d",
                 x, y, w, h, filled ? 1 : 0, r, g, b, a);
    } else if (strcmp(name, "draw_circle") == 0) {
        int cx = 0, cy = 0, radius = 0;
        bool filled = false;
        if (!json_get_int(args, "cx", &cx) || !json_get_int(args, "cy", &cy) ||
            !json_get_int(args, "radius", &radius)) {
            reply_tool_result(id_raw, "draw_circle requires cx, cy, radius", true);
            return;
        }
        json_get_bool(args, "filled", &filled);
        snprintf(cmd, sizeof(cmd), "CIRCLE %d %d %d %d %d %d %d %d",
                 cx, cy, radius, filled ? 1 : 0, r, g, b, a);
    } else if (strcmp(name, "draw_pixel") == 0) {
        int x = 0, y = 0;
        if (!json_get_int(args, "x", &x) || !json_get_int(args, "y", &y)) {
            reply_tool_result(id_raw, "draw_pixel requires x, y", true);
            return;
        }
        snprintf(cmd, sizeof(cmd), "PIXEL %d %d %d %d %d %d", x, y, r, g, b, a);
    } else if (strcmp(name, "img_begin") == 0) {
        int id = 0, w = 0, h = 0, x = 0, y = 0;
        if (!json_get_int(args, "id", &id) || !json_get_int(args, "width", &w) ||
            !json_get_int(args, "height", &h)) {
            reply_tool_result(id_raw, "img_begin requires id, width, height", true);
            return;
        }
        json_get_int(args, "x", &x);
        json_get_int(args, "y", &y);
        snprintf(cmd, sizeof(cmd), "IMG_BEGIN %d %d %d %d %d", id, w, h, x, y);
    } else if (strcmp(name, "img_chunk") == 0) {
        int id = 0, x = 0, y = 0, w = 0, h = 0;
        static char hexdata[MAX_CMD - 64];
        if (!json_get_int(args, "id", &id) || !json_get_int(args, "x", &x) ||
            !json_get_int(args, "y", &y) || !json_get_int(args, "width", &w) ||
            !json_get_int(args, "height", &h) ||
            !json_get_string(args, "hexdata", hexdata, sizeof(hexdata))) {
            reply_tool_result(id_raw, "img_chunk requires id, x, y, width, height, hexdata", true);
            return;
        }
        snprintf(cmd, sizeof(cmd), "IMG_CHUNK %d %d %d %d %d %s", id, x, y, w, h, hexdata);
    } else if (strcmp(name, "img_clear") == 0) {
        int id = 0;
        if (!json_get_int(args, "id", &id)) {
            reply_tool_result(id_raw, "img_clear requires id", true);
            return;
        }
        snprintf(cmd, sizeof(cmd), "IMG_CLEAR %d", id);
    } else if (strcmp(name, "send_raw") == 0) {
        if (!json_get_string(args, "command", cmd, sizeof(cmd))) {
            reply_tool_result(id_raw, "send_raw requires command", true);
            return;
        }
    } else if (strcmp(name, "draw_batch") == 0) {
        static char batch[MAX_LINE];
        if (!json_get_string(args, "commands", batch, sizeof(batch))) {
            reply_tool_result(id_raw, "draw_batch requires commands", true);
            return;
        }
        int sent_count = 0;
        char *line_ptr = batch;
        while (*line_ptr) {
            char *nl = strchr(line_ptr, '\n');
            if (nl) *nl = '\0';
            char *trimmed = (char *)skip_ws(line_ptr);
            if (*trimmed) {
                if (send_udp(trimmed) != 0) {
                    reply_tool_result(id_raw, "Failed to send UDP packet in batch", true);
                    return;
                }
                sent_count++;
            }
            if (!nl) break;
            line_ptr = nl + 1;
        }
        char ok_batch[128];
        snprintf(ok_batch, sizeof(ok_batch), "Sent %d commands to %s:%d",
                 sent_count, g_host, g_port);
        reply_tool_result(id_raw, ok_batch, false);
        return;
    } else {
        char err[128];
        snprintf(err, sizeof(err), "Unknown tool: %s", name);
        reply_tool_result(id_raw, err, true);
        return;
    }

    if (send_udp(cmd) != 0) {
        reply_tool_result(id_raw, "Failed to send UDP packet", true);
        return;
    }

    static char ok_msg[MAX_CMD + 128];
    snprintf(ok_msg, sizeof(ok_msg), "Sent to %s:%d: %s", g_host, g_port, cmd);
    reply_tool_result(id_raw, ok_msg, false);
}

/* ========================= MAIN ========================= */

int main(void) {
    const char *env_host = getenv("GFXUP_HOST");
    if (env_host && *env_host) {
        strncpy(g_host, env_host, sizeof(g_host) - 1);
        g_host[sizeof(g_host) - 1] = '\0';
    }
    const char *env_port = getenv("GFXUP_PORT");
    if (env_port && *env_port) {
        g_port = atoi(env_port);
    }

    g_sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (g_sock < 0) {
        perror("socket");
        return 1;
    }

    memset(&g_addr, 0, sizeof(g_addr));
    g_addr.sin_family = AF_INET;
    g_addr.sin_port = htons((uint16_t)g_port);
    if (inet_pton(AF_INET, g_host, &g_addr.sin_addr) <= 0) {
        fprintf(stderr, "Invalid GFXUP_HOST: %s\n", g_host);
        return 1;
    }

    static char line[MAX_LINE];
    while (fgets(line, sizeof(line), stdin)) {
        char method[64] = {0};
        if (!json_get_string(line, "method", method, sizeof(method))) {
            continue;
        }

        char id_raw[64] = {0};
        bool has_id = json_get_id_raw(line, id_raw, sizeof(id_raw));

        if (strcmp(method, "initialize") == 0) {
            printf("{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{"
                   "\"protocolVersion\":\"2024-11-05\","
                   "\"capabilities\":{\"tools\":{}},"
                   "\"serverInfo\":{\"name\":\"gfxup-mcp\",\"version\":\"0.1.0\"}}}\n",
                   has_id ? id_raw : "null");
            fflush(stdout);
        } else if (strcmp(method, "notifications/initialized") == 0) {
            continue;
        } else if (strcmp(method, "tools/list") == 0) {
            printf("{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":%s}\n",
                   has_id ? id_raw : "null", TOOLS_LIST_JSON);
            fflush(stdout);
        } else if (strcmp(method, "tools/call") == 0) {
            handle_tool_call(has_id ? id_raw : "null", line);
        } else if (has_id) {
            printf("{\"jsonrpc\":\"2.0\",\"id\":%s,\"error\":{"
                   "\"code\":-32601,\"message\":\"Method not found\"}}\n",
                   id_raw);
            fflush(stdout);
        }
    }

    close(g_sock);
    return 0;
}
