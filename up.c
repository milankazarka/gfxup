/*
 * up.c — UDP-based SDL renderer
 *
 * Copyright (c) 2026 Milan Kazarka <milan.kazarka.office@gmail.com>
 *
 * Licensed under the MIT License. See LICENSE for details.
 */

 /* --------------------------------------------------------------------
 * UDP PROTOCOL SPECIFICATION
 * --------------------------------------------------------------------
 *
 * The renderer listens on UDP port 50000 and accepts ASCII commands.
 * Each UDP packet contains a single command.
 *
 * Coordinates use the logical renderer size.
 * Colors use RGBA values in range 0–255.
 *
 * ---------------- COMMANDS ----------------
 *
 * CLEAR
 * CLEAR ALL
 * CLEAR TEXTS
 * CLEAR PRIMITIVES
 * CLEAR IMAGES
 *
 * TEXT x y "string" r g b a
 * Example:
 * TEXT 100 50 "Hello world" 255 255 255 255
 *
 * LINE x1 y1 x2 y2 r g b a
 * Example:
 * LINE 10 10 200 200 255 0 0 255
 *
 * RECT x y width height filled r g b a
 * filled = 0 outline
 * filled = 1 filled rectangle
 * Example:
 * RECT 100 100 200 80 1 0 255 0 255
 *
 * CIRCLE cx cy radius filled r g b a
 * filled = 0 outline
 * filled = 1 filled circle
 *
 * PIXEL x y r g b a
 *
 * ---------------- IMAGE COMMANDS ----------------
 *
 * IMG_BEGIN id width height [x y]
 * Starts a new image stream.
 *
 * IMG_CHUNK id x y width height hexdata
 * hexdata contains width*height pixels encoded as RGBA hex.
 *
 * IMG_CLEAR id
 * Removes an image from the renderer.
 *
 * ---------------- NOTES ----------------
 *
 * - TEXT commands are persistent until:
 *       CLEAR TEXTS
 *       CLEAR ALL
 *
 * - Drawing primitives persist until:
 *       CLEAR PRIMITIVES
 *       CLEAR ALL
 *
 * - Images persist until:
 *       IMG_CLEAR id
 *       CLEAR IMAGES
 *       CLEAR ALL
 *
 * - Rendering order:
 *       Images
 *       Pixels
 *       Lines
 *       Rectangles
 *       Circles
 *       Text
 *
 */

#include <SDL2/SDL.h>
#include <SDL2/SDL_net.h>
#include <SDL2/SDL_ttf.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <math.h>
#include "font_data.h"

#define MAX_UDP_PACKET 65535
#define FONT_SIZE 18
#define MAX_COMMANDS 4096
#define MAX_EVENTS 128

/* ========================= COMMAND STRUCTS ========================= */

typedef struct {
    char text[512];
    int x, y;
    Uint8 r, g, b, a;
    SDL_Texture *tex;
    int tex_w, tex_h;
} TextCommand;

typedef struct {
    int x1, y1, x2, y2;
    int thickness;
    Uint8 r, g, b, a;
} LineCommand;

typedef struct {
    int x1, y1, x2, y2, x3, y3;
    Uint8 r, g, b, a;
} TriCommand;

typedef struct {
    int x, y, w, h;
    bool filled;
    Uint8 r, g, b, a;
} RectCommand;

typedef struct {
    int x, y, w, h, radius;
    bool filled;
    Uint8 r, g, b, a;
} RRectCommand;

typedef struct {
    int cx, cy, radius;
    bool filled;
    Uint8 r, g, b, a;
} CircleCommand;

typedef struct {
    int x, y;
    Uint8 r, g, b, a;
} PixelCommand;

typedef struct {
    int id;
    int width;
    int height;
    int x;
    int y;
    SDL_Texture *texture;
    bool active;
} ImageCommand;

/* ========================= STORAGE ========================= */

TextCommand text_cmds[MAX_COMMANDS]; int text_count=0;
LineCommand line_cmds[MAX_COMMANDS]; int line_count=0;
TriCommand tri_cmds[MAX_COMMANDS]; int tri_count=0;
RectCommand rect_cmds[MAX_COMMANDS]; int rect_count=0;
RRectCommand rrect_cmds[MAX_COMMANDS]; int rrect_count=0;
CircleCommand circle_cmds[MAX_COMMANDS]; int circle_count=0;
PixelCommand pixel_cmds[MAX_COMMANDS]; int pixel_count=0;
ImageCommand image_cmds[MAX_COMMANDS]; int image_count=0;
bool in_frame = false;
char pending_screenshot[512] = {0};

char event_queue[MAX_EVENTS][96];
int event_head = 0;
int event_count = 0;

static void push_event(const char *ev) {
    if (event_count >= MAX_EVENTS) {
        event_head = (event_head + 1) % MAX_EVENTS;
        event_count--;
    }
    int idx = (event_head + event_count) % MAX_EVENTS;
    strncpy(event_queue[idx], ev, 95);
    event_queue[idx][95] = '\0';
    event_count++;
}

/* ========================= HELPERS ========================= */

static void die(const char *msg) {
    fprintf(stderr,"%s: %s\n",msg,SDL_GetError());
    exit(1);
}

ImageCommand* find_image(int id) {
    for(int i=0;i<image_count;i++)
        if(image_cmds[i].id == id)
            return &image_cmds[i];
    return NULL;
}

void draw_filled_circle(SDL_Renderer *renderer,
                        int cx, int cy, int radius,
                        Uint8 r, Uint8 g, Uint8 b, Uint8 a)
{
    const int segments = 64;
    SDL_Color color = { r, g, b, a };
    SDL_Vertex verts[segments * 3];

    for(int i = 0; i < segments; i++)
    {
        float angle1 = (float)i / segments * 2.0f * M_PI;
        float angle2 = (float)(i + 1) / segments * 2.0f * M_PI;

        verts[i*3 + 0].position.x = (float)cx;
        verts[i*3 + 0].position.y = (float)cy;
        verts[i*3 + 0].color = color;
        verts[i*3 + 0].tex_coord.x = 0;
        verts[i*3 + 0].tex_coord.y = 0;

        verts[i*3 + 1].position.x = cx + cosf(angle1) * radius;
        verts[i*3 + 1].position.y = cy + sinf(angle1) * radius;
        verts[i*3 + 1].color = color;
        verts[i*3 + 1].tex_coord.x = 0;
        verts[i*3 + 1].tex_coord.y = 0;

        verts[i*3 + 2].position.x = cx + cosf(angle2) * radius;
        verts[i*3 + 2].position.y = cy + sinf(angle2) * radius;
        verts[i*3 + 2].color = color;
        verts[i*3 + 2].tex_coord.x = 0;
        verts[i*3 + 2].tex_coord.y = 0;
    }

    SDL_RenderGeometry(renderer, NULL, verts, segments * 3, NULL, 0);
}

void draw_circle_outline(SDL_Renderer *renderer,
                         int cx, int cy, int radius,
                         Uint8 r, Uint8 g, Uint8 b, Uint8 a)
{
    const int segments = 64;
    SDL_SetRenderDrawColor(renderer, r, g, b, a);
    SDL_Point points[segments + 1];

    for(int i = 0; i <= segments; i++)
    {
        float angle = (float)i / segments * 2.0f * M_PI;
        points[i].x = cx + cosf(angle) * radius;
        points[i].y = cy + sinf(angle) * radius;
    }

    SDL_RenderDrawLines(renderer, points, segments + 1);
}

static void free_text_textures(void) {
    for (int i = 0; i < text_count; i++) {
        if (text_cmds[i].tex) {
            SDL_DestroyTexture(text_cmds[i].tex);
            text_cmds[i].tex = NULL;
        }
    }
}

static void draw_thick_line(SDL_Renderer *renderer,
                            int x1, int y1, int x2, int y2, int thickness,
                            Uint8 r, Uint8 g, Uint8 b, Uint8 a)
{
    if (thickness <= 1) {
        SDL_SetRenderDrawColor(renderer, r, g, b, a);
        SDL_RenderDrawLine(renderer, x1, y1, x2, y2);
        return;
    }
    float dx = (float)(x2 - x1);
    float dy = (float)(y2 - y1);
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 0.001f) return;
    float nx = -dy / len * ((float)thickness * 0.5f);
    float ny =  dx / len * ((float)thickness * 0.5f);
    SDL_Color col = { r, g, b, a };
    SDL_Vertex v[6];
    float px[4] = { x1 + nx, x2 + nx, x2 - nx, x1 - nx };
    float py[4] = { y1 + ny, y2 + ny, y2 - ny, y1 - ny };
    int idx[6] = { 0, 1, 2, 0, 2, 3 };
    for (int i = 0; i < 6; i++) {
        v[i].position.x = px[idx[i]];
        v[i].position.y = py[idx[i]];
        v[i].color = col;
        v[i].tex_coord.x = 0;
        v[i].tex_coord.y = 0;
    }
    SDL_RenderGeometry(renderer, NULL, v, 6, NULL, 0);
}

static void draw_rounded_rect_filled(SDL_Renderer *renderer,
                                     int x, int y, int w, int h, int rad,
                                     Uint8 r, Uint8 g, Uint8 b, Uint8 a)
{
    if (rad < 0) rad = 0;
    if (rad > w / 2) rad = w / 2;
    if (rad > h / 2) rad = h / 2;
    SDL_SetRenderDrawColor(renderer, r, g, b, a);
    if (rad == 0) {
        SDL_Rect full = { x, y, w, h };
        SDL_RenderFillRect(renderer, &full);
        return;
    }
    SDL_Rect r1 = { x + rad, y, w - 2 * rad, h };
    SDL_Rect r2 = { x, y + rad, rad, h - 2 * rad };
    SDL_Rect r3 = { x + w - rad, y + rad, rad, h - 2 * rad };
    SDL_RenderFillRect(renderer, &r1);
    SDL_RenderFillRect(renderer, &r2);
    SDL_RenderFillRect(renderer, &r3);

    const int segs = 12;
    SDL_Color col = { r, g, b, a };
    int cxs[4] = { x + rad, x + w - rad, x + w - rad, x + rad };
    int cys[4] = { y + rad, y + rad, y + h - rad, y + h - rad };
    float a0s[4] = { (float)M_PI, (float)(1.5 * M_PI), 0.0f, (float)(0.5 * M_PI) };
    SDL_Vertex verts[segs * 3];
    for (int c = 0; c < 4; c++) {
        for (int i = 0; i < segs; i++) {
            float ang1 = a0s[c] + (float)i / segs * (float)(0.5 * M_PI);
            float ang2 = a0s[c] + (float)(i + 1) / segs * (float)(0.5 * M_PI);
            verts[i*3 + 0] = (SDL_Vertex){{(float)cxs[c], (float)cys[c]}, col, {0, 0}};
            verts[i*3 + 1] = (SDL_Vertex){{cxs[c] + cosf(ang1) * rad, cys[c] + sinf(ang1) * rad}, col, {0, 0}};
            verts[i*3 + 2] = (SDL_Vertex){{cxs[c] + cosf(ang2) * rad, cys[c] + sinf(ang2) * rad}, col, {0, 0}};
        }
        SDL_RenderGeometry(renderer, NULL, verts, segs * 3, NULL, 0);
    }
}

static void save_screenshot(SDL_Renderer *renderer, const char *path) {
    int out_w = 0, out_h = 0;
    if (SDL_GetRendererOutputSize(renderer, &out_w, &out_h) != 0) return;
    SDL_Surface *surf = SDL_CreateRGBSurfaceWithFormat(0, out_w, out_h, 32,
                                                       SDL_PIXELFORMAT_ARGB8888);
    if (!surf) return;
    if (SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_ARGB8888,
                             surf->pixels, surf->pitch) == 0) {
        SDL_SaveBMP(surf, path);
    }
    SDL_FreeSurface(surf);
}

/* ========================= RENDER ========================= */

void redraw(SDL_Renderer *renderer, TTF_Font *font, float dpi_scale) {
    SDL_SetRenderDrawColor(renderer,0,0,0,255);
    SDL_RenderClear(renderer);

    /* --- Images first --- */
    for(int i=0;i<image_count;i++){
        if(image_cmds[i].active && image_cmds[i].texture){
            SDL_Rect dst={
                image_cmds[i].x,
                image_cmds[i].y,
                image_cmds[i].width,
                image_cmds[i].height
            };
            SDL_RenderCopy(renderer,image_cmds[i].texture,NULL,&dst);
        }
    }

    /* --- Pixels --- */
    for(int i=0;i<pixel_count;i++){
        PixelCommand *p=&pixel_cmds[i];
        SDL_SetRenderDrawColor(renderer,p->r,p->g,p->b,p->a);
        SDL_RenderDrawPoint(renderer,p->x,p->y);
    }

    /* --- Triangles --- */
    for(int i=0;i<tri_count;i++){
        TriCommand *tr=&tri_cmds[i];
        SDL_Color col={tr->r,tr->g,tr->b,tr->a};
        SDL_Vertex v[3]={
            {{(float)tr->x1,(float)tr->y1},col,{0,0}},
            {{(float)tr->x2,(float)tr->y2},col,{0,0}},
            {{(float)tr->x3,(float)tr->y3},col,{0,0}}
        };
        SDL_RenderGeometry(renderer,NULL,v,3,NULL,0);
    }

    /* --- Lines --- */
    for(int i=0;i<line_count;i++){
        LineCommand *l=&line_cmds[i];
        draw_thick_line(renderer,l->x1,l->y1,l->x2,l->y2,l->thickness,
                        l->r,l->g,l->b,l->a);
    }

    /* --- Rectangles --- */
    for(int i=0;i<rect_count;i++){
        RectCommand *r=&rect_cmds[i];
        SDL_Rect rect={r->x,r->y,r->w,r->h};
        SDL_SetRenderDrawColor(renderer,r->r,r->g,r->b,r->a);
        if(r->filled) SDL_RenderFillRect(renderer,&rect);
        else SDL_RenderDrawRect(renderer,&rect);
    }

    /* --- Rounded Rectangles --- */
    for(int i=0;i<rrect_count;i++){
        RRectCommand *rr=&rrect_cmds[i];
        if(rr->filled)
            draw_rounded_rect_filled(renderer,rr->x,rr->y,rr->w,rr->h,rr->radius,
                                     rr->r,rr->g,rr->b,rr->a);
        else {
            SDL_Rect outline={rr->x,rr->y,rr->w,rr->h};
            SDL_SetRenderDrawColor(renderer,rr->r,rr->g,rr->b,rr->a);
            SDL_RenderDrawRect(renderer,&outline);
        }
    }

    /* --- Circles --- */
    for(int i=0;i<circle_count;i++){
        CircleCommand *c=&circle_cmds[i];
        if(c->filled)
            draw_filled_circle(renderer,
                            c->cx,c->cy,c->radius,
                            c->r,c->g,c->b,c->a);
        else
            draw_circle_outline(renderer,
                                c->cx,c->cy,c->radius,
                                c->r,c->g,c->b,c->a);
    }

    /* --- Text (cached textures) --- */
    for(int i=0;i<text_count;i++){
        TextCommand *t=&text_cmds[i];
        if(!t->tex){
            SDL_Color color={t->r,t->g,t->b,t->a};
            SDL_Surface *surf=TTF_RenderUTF8_Blended(font,t->text,color);
            if(!surf) continue;
            t->tex=SDL_CreateTextureFromSurface(renderer,surf);
            t->tex_w=surf->w;
            t->tex_h=surf->h;
            SDL_FreeSurface(surf);
            if(!t->tex) continue;
        }
        SDL_FRect dst={(float)t->x,(float)t->y,(float)t->tex_w/dpi_scale,(float)t->tex_h/dpi_scale};
        SDL_RenderCopyF(renderer,t->tex,NULL,&dst);
    }
}

/* ========================= COMMAND HANDLER ========================= */

void handle_command(SDL_Renderer *renderer,const char *cmd_str){

    char op[32]; int n=0;
    if(sscanf(cmd_str,"%31s%n",op,&n)!=1) return;
    const char *args=cmd_str+n;

    /* --------------------- FRAME CONTROL --------------------- */
    if(strcmp(op,"BEGIN_FRAME")==0){
        in_frame = true;
        return;
    }
    if(strcmp(op,"END_FRAME")==0){
        in_frame = false;
        return;
    }

    /* --------------------- SCREENSHOT --------------------- */
    if(strcmp(op,"SCREENSHOT")==0){
        char path[512];
        if(sscanf(args," \"%511[^\"]\"",path)==1 || sscanf(args,"%511s",path)==1){
            strncpy(pending_screenshot,path,sizeof(pending_screenshot)-1);
            pending_screenshot[sizeof(pending_screenshot)-1]='\0';
        }
        return;
    }

    /* --------------------- CLEAR --------------------- */
    if(strcmp(op,"CLEAR")==0){
        char sub[32];
        if(sscanf(args,"%31s",sub)==1){
            if(strcmp(sub,"ALL")==0){
                free_text_textures();
                text_count = line_count = tri_count = rect_count = rrect_count = circle_count = pixel_count = 0;
                for(int i=0;i<image_count;i++){
                    if(image_cmds[i].texture)
                        SDL_DestroyTexture(image_cmds[i].texture);
                }
                image_count = 0;
            }
            else if(strcmp(sub,"PRIMITIVES")==0){
                line_count = tri_count = rect_count = rrect_count = circle_count = pixel_count = 0;
            }
            else if(strcmp(sub,"TEXTS")==0){
                free_text_textures();
                text_count = 0;
            }
            else if(strcmp(sub,"IMAGES")==0){
                for(int i=0;i<image_count;i++){
                    if(image_cmds[i].texture)
                        SDL_DestroyTexture(image_cmds[i].texture);
                }
                image_count = 0;
            }
        } else {
            // Default: clear primitives
            line_count = rect_count = circle_count = pixel_count = 0;
        }
        return;
    }

    /* --------------------- TEXT --------------------- */
    else if(strcmp(op,"TEXT")==0 && text_count<MAX_COMMANDS){
        int x,y,r,g,b,a; char text[512];
        if(sscanf(args,"%d %d \"%511[^\"]\" %d %d %d %d",
            &x,&y,text,&r,&g,&b,&a)==7){
            TextCommand *t=&text_cmds[text_count++];
            strncpy(t->text,text,511);
            t->text[511]='\0';
            t->x=x;t->y=y;t->r=r;t->g=g;t->b=b;t->a=a;
            t->tex=NULL;t->tex_w=0;t->tex_h=0;
        }
        return;
    }

    /* --------------------- LINE --------------------- */
    else if(strcmp(op,"LINE")==0 && line_count<MAX_COMMANDS){
        int x1,y1,x2,y2,r,g,b,a,thickness=1;
        int parsed=sscanf(args,"%d %d %d %d %d %d %d %d %d",
            &x1,&y1,&x2,&y2,&r,&g,&b,&a,&thickness);
        if(parsed>=8){
            LineCommand *l=&line_cmds[line_count++];
            l->x1=x1;l->y1=y1;l->x2=x2;l->y2=y2;
            l->thickness=(thickness>0)?thickness:1;
            l->r=r;l->g=g;l->b=b;l->a=a;
        }
        return;
    }

    /* --------------------- TRI --------------------- */
    else if(strcmp(op,"TRI")==0 && tri_count<MAX_COMMANDS){
        int x1,y1,x2,y2,x3,y3,r,g,b,a;
        if(sscanf(args,"%d %d %d %d %d %d %d %d %d %d",
            &x1,&y1,&x2,&y2,&x3,&y3,&r,&g,&b,&a)==10){
            TriCommand *tr=&tri_cmds[tri_count++];
            tr->x1=x1;tr->y1=y1;tr->x2=x2;tr->y2=y2;tr->x3=x3;tr->y3=y3;
            tr->r=r;tr->g=g;tr->b=b;tr->a=a;
        }
        return;
    }

    /* --------------------- RRECT --------------------- */
    else if(strcmp(op,"RRECT")==0 && rrect_count<MAX_COMMANDS){
        int x,y,w,h,radius,filled,r,g,b,a;
        if(sscanf(args,"%d %d %d %d %d %d %d %d %d %d",
            &x,&y,&w,&h,&radius,&filled,&r,&g,&b,&a)==10){
            RRectCommand *rr=&rrect_cmds[rrect_count++];
            rr->x=x; rr->y=y; rr->w=w; rr->h=h; rr->radius=radius;
            rr->filled=filled; rr->r=r; rr->g=g; rr->b=b; rr->a=a;
        }
        return;
    }

    /* --------------------- RECT --------------------- */
    else if(strcmp(op,"RECT")==0 && rect_count<MAX_COMMANDS){
        int x,y,w,h,filled,r,g,b,a;
        if(sscanf(args,"%d %d %d %d %d %d %d %d %d",
            &x,&y,&w,&h,&filled,&r,&g,&b,&a)==9){
            RectCommand *rc=&rect_cmds[rect_count++];
            rc->x=x; rc->y=y; rc->w=w; rc->h=h;
            rc->filled=filled; rc->r=r; rc->g=g; rc->b=b; rc->a=a;
        }
        return;
    }

    /* --------------------- CIRCLE --------------------- */
    else if(strcmp(op,"CIRCLE")==0 && circle_count<MAX_COMMANDS){
        int cx,cy,radius,filled,r,g,b,a;
        if(sscanf(args,"%d %d %d %d %d %d %d %d",
            &cx,&cy,&radius,&filled,&r,&g,&b,&a)==8){
            CircleCommand *c=&circle_cmds[circle_count++];
            c->cx=cx; c->cy=cy; c->radius=radius;
            c->filled=filled; c->r=r; c->g=g; c->b=b; c->a=a;
        }
        return;
    }

    /* --------------------- PIXEL --------------------- */
    else if(strcmp(op,"PIXEL")==0 && pixel_count<MAX_COMMANDS){
        int x,y,r,g,b,a;
        if(sscanf(args,"%d %d %d %d %d %d",&x,&y,&r,&g,&b,&a)==6){
            PixelCommand *p=&pixel_cmds[pixel_count++];
            p->x=x; p->y=y; p->r=r; p->g=g; p->b=b; p->a=a;
        }
        return;
    }

    /* ================= IMAGE SUPPORT ================= */
    else if(strcmp(op,"IMG_BEGIN")==0 && image_count<MAX_COMMANDS){
        int id,w,h; int x=0,y=0;
        if(sscanf(args,"%d %d %d %d %d",&id,&w,&h,&x,&y)>=3){
            ImageCommand *img=find_image(id);
            if(!img){
                img=&image_cmds[image_count++];
                img->id=id;
            } else if(img->texture){
                SDL_DestroyTexture(img->texture);
            }

            img->x = x; img->y = y; img->width=w; img->height=h;
            img->texture=SDL_CreateTexture(renderer,SDL_PIXELFORMAT_RGBA8888,
                                           SDL_TEXTUREACCESS_STREAMING,w,h);
            SDL_SetTextureBlendMode(img->texture,SDL_BLENDMODE_BLEND);
            img->active=true;
        }
        return;
    }

    else if(strcmp(op,"IMG_CHUNK")==0){
        int id,x,y,w,h;
        if(sscanf(args,"%d %d %d %d %d",&id,&x,&y,&w,&h)!=5) return;

        int skip=0;
        sscanf(args,"%*d %*d %*d %*d %*d%n",&skip);
        const char *hexdata=args+skip; while(*hexdata==' ') hexdata++;

        ImageCommand *img=find_image(id);
        if(!img||!img->texture) return;

        int pixels=w*h;
        Uint32 *buffer=malloc(pixels*sizeof(Uint32));
        if(!buffer) return;

        for(int i=0;i<pixels;i++){
            char tmp[9]; memcpy(tmp,hexdata+i*8,8); tmp[8]=0;
            buffer[i]=(Uint32)strtoul(tmp,NULL,16);
        }

        SDL_Rect rect={x,y,w,h};
        SDL_UpdateTexture(img->texture,&rect,buffer,w*sizeof(Uint32));
        free(buffer);
        return;
    }

    else if(strcmp(op,"IMG_CLEAR")==0){
        int id;
        if(sscanf(args,"%d",&id)==1){
            for(int i=0;i<image_count;i++){
                if(image_cmds[i].id==id){
                    if(image_cmds[i].texture)
                        SDL_DestroyTexture(image_cmds[i].texture);
                    image_cmds[i] = image_cmds[image_count-1];
                    image_count--;
                    break;
                }
            }
        }
        return;
    }
}

/* ========================= MAIN ========================= */

int main(int argc,char *argv[]){
    if(argc<2){ printf("Usage: %s WIDTHxHEIGHT\n",argv[0]); return 1; }
    int width=0,height=0;
    if(sscanf(argv[1],"%dx%d",&width,&height)!=2){ printf("Invalid resolution\n"); return 1; }

    if(SDL_Init(SDL_INIT_VIDEO)!=0) die("SDL_Init failed");
    if(SDLNet_Init()<0) die("SDLNet_Init failed");
    if(TTF_Init()==-1) die("TTF_Init failed");

    SDL_Window *window=SDL_CreateWindow("up",
                        SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,width,height,
                        SDL_WINDOW_ALLOW_HIGHDPI);
    if(!window) die("Window failed");

    SDL_Renderer *renderer=SDL_CreateRenderer(window,-1,
                        SDL_RENDERER_ACCELERATED|SDL_RENDERER_PRESENTVSYNC);
    if(!renderer) die("Renderer failed");

    int out_w=width, out_h=height;
    SDL_GetRendererOutputSize(renderer,&out_w,&out_h);
    float dpi_scale=(width>0)?((float)out_w/(float)width):1.0f;
    if(dpi_scale<1.0f) dpi_scale=1.0f;

    SDL_RWops *rw=SDL_RWFromConstMem(fonts_LiberationSans_Regular_ttf,
                                     fonts_LiberationSans_Regular_ttf_len);
    if(!rw) die("RWFromConstMem failed");

    TTF_Font *font=TTF_OpenFontRW(rw,1,(int)lroundf(FONT_SIZE*dpi_scale));
    if(!font) die("TTF_OpenFontRW failed");

    SDL_SetRenderDrawBlendMode(renderer,SDL_BLENDMODE_BLEND);
    SDL_RenderSetLogicalSize(renderer,width,height);

    UDPsocket sock=SDLNet_UDP_Open(50000);
    if(!sock) die("UDP open failed");

    UDPpacket *packet=SDLNet_AllocPacket(MAX_UDP_PACKET);
    if(!packet) die("Packet alloc failed");

    bool running=true;

    while(running){
        SDL_Event e;
        while(SDL_PollEvent(&e)){
            char evbuf[96];
            if(e.type==SDL_QUIT) running=false;
            else if(e.type==SDL_KEYDOWN && !e.key.repeat){
                snprintf(evbuf,sizeof(evbuf),"KEY_DOWN %s",SDL_GetKeyName(e.key.keysym.sym));
                push_event(evbuf);
            }
            else if(e.type==SDL_KEYUP){
                snprintf(evbuf,sizeof(evbuf),"KEY_UP %s",SDL_GetKeyName(e.key.keysym.sym));
                push_event(evbuf);
            }
            else if(e.type==SDL_MOUSEBUTTONDOWN){
                snprintf(evbuf,sizeof(evbuf),"MOUSE_DOWN %d %d %d",e.button.button,e.button.x,e.button.y);
                push_event(evbuf);
            }
            else if(e.type==SDL_MOUSEBUTTONUP){
                snprintf(evbuf,sizeof(evbuf),"MOUSE_UP %d %d %d",e.button.button,e.button.x,e.button.y);
                push_event(evbuf);
            }
            else if(e.type==SDL_MOUSEWHEEL){
                snprintf(evbuf,sizeof(evbuf),"WHEEL %d %d",e.wheel.x,e.wheel.y);
                push_event(evbuf);
            }
        }

        int received;
        while((received=SDLNet_UDP_Recv(sock,packet))!=0){
            if(packet->len>=MAX_UDP_PACKET) packet->len=MAX_UDP_PACKET-1;
            packet->data[packet->len]=0;
            if(strncmp((char*)packet->data,"POLL_EVENTS",11)==0){
                static char reply[8192];
                size_t pos = 0;
                if(event_count == 0){
                    strcpy(reply,"NONE");
                    pos = 4;
                } else {
                    for(int i=0;i<event_count;i++){
                        int idx=(event_head+i)%MAX_EVENTS;
                        size_t elen=strlen(event_queue[idx]);
                        if(pos+elen+2>=sizeof(reply)) break;
                        if(i>0) reply[pos++]='\n';
                        memcpy(reply+pos,event_queue[idx],elen);
                        pos+=elen;
                    }
                    reply[pos]='\0';
                    event_head=0;
                    event_count=0;
                }
                UDPpacket *outp=SDLNet_AllocPacket((int)pos+1);
                if(outp){
                    outp->address=packet->address;
                    memcpy(outp->data,reply,pos);
                    outp->len=(int)pos;
                    SDLNet_UDP_Send(sock,-1,outp);
                    SDLNet_FreePacket(outp);
                }
                continue;
            }
            handle_command(renderer,(char*)packet->data);
        }

        if(!in_frame){
            redraw(renderer,font,dpi_scale);
            if(pending_screenshot[0]){
                save_screenshot(renderer,pending_screenshot);
                pending_screenshot[0]='\0';
            }
            SDL_RenderPresent(renderer);
        }
        SDL_Delay(1);
    }

    free_text_textures();
    for(int i=0;i<image_count;i++)
        if(image_cmds[i].texture) SDL_DestroyTexture(image_cmds[i].texture);

    SDLNet_FreePacket(packet);
    SDLNet_UDP_Close(sock);
    TTF_CloseFont(font);
    TTF_Quit();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDLNet_Quit();
    SDL_Quit();
    return 0;
}
