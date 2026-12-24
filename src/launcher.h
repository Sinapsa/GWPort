/* The launcher (launcher.c): settings window shown when gwport.exe is
 * started like a player would (no --game-dir), and the gwport.ini it writes. */
#ifndef GWPORT_LAUNCHER_H
#define GWPORT_LAUNCHER_H

#include <windows.h>

enum { VIEW_CLASSIC, VIEW_CLASSICWIDE, VIEW_MODERN };
enum { SPEED_SLOW, SPEED_NORMAL, SPEED_FAST };
enum { VIDEOS_ALL, VIDEOS_NOINTRO, VIDEOS_NONE };
enum { SCROLL_SLOW, SCROLL_MEDIUM, SCROLL_FAST };

typedef struct {
    char game_dir[MAX_PATH];
    int view;         /* VIEW_* */
    int fullscreen;   /* start in borderless fullscreen */
    int speed;        /* SPEED_*: 30 / 45 / 60 turns (and frames) per second */
    int vsync;        /* pictures wait for the display's refresh (GWPORT_VSYNC) */
    int videos;       /* VIDEOS_* */
    int show;         /* show the launcher at start */
    int ripples;      /* water ripples and glints (fx.c; Numpad 1) */
    int waves;        /* shore waves (fx.c; Numpad 2) */
    int goop;         /* GOOP shine (fx.c; Numpad 3) */
    int scroll;       /* SCROLL_*: map scroll speed (+ / - while playing) */
    int plants;       /* 1: plants spread more slowly on a full map (GWPORT_PLANT_BALANCE=0 when off) */
    int group_wait;   /* 1: a group's queued step leaves together (GWPORT_GROUP_QUEUE=wait), 0: each member alone (stagger) */
    int pathfind;     /* 1: A* routes (ER bio/src/pathfind.cpp), 0: v1.1 movement (GWPORT_PATHFIND=v11) */
    int smooth;       /* in-between pictures and the glide while scrolling (0: GWPORT_PRESENT_FPS=0, GWPORT_GLIDE=0) */
    int filter;       /* 0 sharp, (1 old EPX: read as sharp + epx), 2 CRT, 3 CRT Pro, 4 CRT Guest (lbScreenFilter; Numpad 7 while playing) */
    int epx;          /* 1: EPX smoothing (lbScreenEpx; Numpad 9 while playing), under Sharp, CRT, CRT Pro */
    int ntsc;         /* 0 off, 1 simple, 2 Guest (lbScreenNtsc; Numpad 8 while playing) */
    int panel;        /* 0 original size, 1 fitted to the height (GWPORT_PANEL=fit, Modern wide) */
    int wasd;         /* W A S D scroll the map (GWPORT_WASD=1, hotkeys.c) */
    char net_address[64];   /* network play: the host to join (the Multiplay screen's address field, net.c) */
    int net_port;           /* network play: the TCP port (the port field) */
    int net_internet;       /* network play: 1 INTERNET (UPnP opens the port on the router), 0 LOCAL */
    int controls;     /* 0 classic (v1.1's mouse buttons), 1 modern (GWPORT_CONTROLS=modern, input.c) */
    int load_slot;    /* 1..8: load this save slot at start (Continue); not in gwport.ini */
    int start_level;  /* Play from level: 1..25 */
    int start_brief;  /* Play from level: 1 = stop on the level's briefing screen, 0 = straight into the level */
    int stars;        /* the launcher's stars drift and twinkle (launcher_stars) */
    int big;          /* 1: the launcher window twice its size (launcher_size = large) */
    int helix;        /* the sidebar's DNA helix turns (launcher_helix) */
    int debug;        /* 1: a console window and logs\gwport_*.log beside gwport.exe (GWPORT_CONSOLE=1, main.c) */
    int play_level;   /* the PLAY button: start a new game at start_level (GWPORT_START); not in gwport.ini */
} GwSettings;

/* gwport.ini next to the executable; defaults for missing keys */
void launcher_load(GwSettings *s);
void launcher_save_net(const char *address, int port, int internet);   /* net.c: the Multiplay screen's fields */
/* nonzero when dir holds a Gene Wars v1.1 GAME folder the port can run */
int launcher_folder_ok(const char *dir);
/* runs the window; 1 = start the game with *s, 0 = quit */
int launcher_run(GwSettings *s);
/* passes the settings to the port (the GWPORT_* variables it reads);
 * load_slot also skips the intro films */
void launcher_apply(const GwSettings *s);

#endif
