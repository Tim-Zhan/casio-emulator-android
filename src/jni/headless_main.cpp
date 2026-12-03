/*
 * Headless driver for the emulator core.
 *
 * It links the exact same core + SDL shim as the Android build, then replays a
 * script (tick / tap / shot) from stdin. Every shot is written as raw
 * ARGB8888 so the test harness can diff it pixel by pixel against a reference
 * frame. This is how the Android rendering path is verified without a device.
 */
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "Emulator.hpp"
#include "SDL.h"

using namespace casioemu;

static std::vector<Uint32> g_buf;
static int g_w = 0, g_h = 0;

static bool grab()
{
    int w = 0, h = 0;
    SDL_ShimSurfaceSize(&w, &h);
    if (w <= 0 || h <= 0) return false;
    g_w = w; g_h = h;
    g_buf.assign((size_t)w * h, 0);
    return SDL_ShimTakeFrame(g_buf.data(), &g_w, &g_h) != 0;
}

static void write_raw(const char *path)
{
    FILE *fp = fopen(path, "wb");
    if (!fp) { fprintf(stderr, "cannot write %s\n", path); return; }
    int hdr[2] = { g_w, g_h };
    fwrite(hdr, sizeof(hdr), 1, fp);
    fwrite(g_buf.data(), 4, g_buf.size(), fp);
    fclose(fp);
    fprintf(stderr, "shot %s (%dx%d)\n", path, g_w, g_h);
}

int main(int argc, char **argv)
{
    if (argc < 2)
    {
        fprintf(stderr, "usage: %s <model_dir>  (commands on stdin)\n", argv[0]);
        return 2;
    }

    std::map<std::string, std::string> args;
    args["model"] = argv[1];

    Emulator emu(args, true);       /* paused: we drive the clock ourselves */
    emu.Shutdown();                 /* stop the background tick thread      */

    char line[512];
    while (fgets(line, sizeof(line), stdin))
    {
        char cmd[64] = { 0 };
        if (sscanf(line, "%63s", cmd) != 1) continue;

        if (strcmp(cmd, "tick") == 0)
        {
            long n = 0;
            sscanf(line, "%*s %ld", &n);
            for (long i = 0; i < n; ++i) emu.Tick();
        }
        else if (strcmp(cmd, "tap") == 0)
        {
            int x = 0, y = 0, ms = 15;
            sscanf(line, "%*s %d %d %d", &x, &y, &ms);
            long hold = (long)ms * 2048;
            SDL_Event ev;
            SDL_zero(ev);
            ev.type = SDL_MOUSEBUTTONDOWN;
            ev.button.type = SDL_MOUSEBUTTONDOWN;
            ev.button.button = SDL_BUTTON_LEFT;
            ev.button.state = SDL_PRESSED;
            ev.button.x = x;
            ev.button.y = y;
            emu.UIEvent(ev);
            for (long i = 0; i < hold; ++i) emu.Tick();
            ev.type = SDL_MOUSEBUTTONUP;
            ev.button.type = SDL_MOUSEBUTTONUP;
            ev.button.state = SDL_RELEASED;
            emu.UIEvent(ev);
            for (long i = 0; i < hold; ++i) emu.Tick();
        }
        else if (strcmp(cmd, "shot") == 0)
        {
            char path[400] = { 0 };
            sscanf(line, "%*s %399s", path);
            emu.Frame();
            if (!grab()) fprintf(stderr, "no frame presented\n");
            write_raw(path);
        }
        else if (strcmp(cmd, "quit") == 0)
        {
            break;
        }
        else
        {
            fprintf(stderr, "unknown command '%s'\n", cmd);
        }
    }
    return 0;
}
