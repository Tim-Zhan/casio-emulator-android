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
#include <chrono>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "Emulator.hpp"
#include "Chipset/Chipset.hpp"
#include "Chipset/CPU.hpp"
#include "Chipset/MMU.hpp"
#include "SDL.h"

using namespace casioemu;

static std::vector<Uint32> g_buf;
static int g_w = 0, g_h = 0;

static double now_ms()
{
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

/* Tearing an emulator down means stopping its tick thread first: the thread
 * only leaves its loop once Shutdown() clears the running flag, and the
 * destructor joins it. Skipping the call makes the join wait forever. */
static void stop_emu(std::unique_ptr<Emulator> &emu)
{
    if (!emu) return;
    emu->Shutdown();
    emu.reset();
}

static std::unique_ptr<Emulator> make_emu(const std::string &dir)
{
    std::map<std::string, std::string> args;
    args["model"] = dir;
    std::unique_ptr<Emulator> emu(new Emulator(args, true));
    emu->Shutdown();
    return emu;
}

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

    std::unique_ptr<Emulator> emu(new Emulator(args, true));  /* paused: we drive the clock ourselves */
    emu->Shutdown();                                          /* stop the background tick thread      */

    char line[512];
    while (fgets(line, sizeof(line), stdin))
    {
        char cmd[64] = { 0 };
        if (sscanf(line, "%63s", cmd) != 1) continue;

        if (strcmp(cmd, "tick") == 0)
        {
            long n = 0;
            sscanf(line, "%*s %ld", &n);
            for (long i = 0; i < n; ++i) emu->Tick();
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
            emu->UIEvent(ev);
            for (long i = 0; i < hold; ++i) emu->Tick();
            ev.type = SDL_MOUSEBUTTONUP;
            ev.button.type = SDL_MOUSEBUTTONUP;
            ev.button.state = SDL_RELEASED;
            emu->UIEvent(ev);
            for (long i = 0; i < hold; ++i) emu->Tick();
        }
        else if (strcmp(cmd, "restart") == 0)
        {
            /* the model switch: stop, rebuild for the other model, draw once */
            char dir[400] = { 0 };
            sscanf(line, "%*s %399s", dir);
            double t0 = now_ms();
            stop_emu(emu);
            double t1 = now_ms();
            emu = make_emu(dir);
            double t2 = now_ms();
            emu->Frame();
            double t3 = now_ms();
            fprintf(stderr, "restart %.1f ms (stop %.1f + build %.1f + frame %.1f)\n",
                    t3 - t0, t1 - t0, t2 - t1, t3 - t2);
        }
        else if (strcmp(cmd, "stat") == 0)
        {
            /* core state dump: used to reason about a model that stays blank */
            CPU &cpu = emu->chipset.cpu;
            MMU &mmu = emu->chipset.mmu;
            int on0 = 0, on1 = 0;
            for (int i = 0; i != 64 * 32; ++i)
            {
                uint8_t b0 = mmu.ReadData(0xF800 + i);
                for (uint8_t m = 1; m; m <<= 1) if (b0 & m) ++on0;
                if (emu->hardware_id == HW_CLASSWIZ_II)
                {
                    uint8_t b1 = mmu.ReadData(0x89000 + i);
                    for (uint8_t m = 1; m; m <<= 1) if (b1 & m) ++on1;
                }
            }
            fprintf(stderr, "[stat] pc=%04X psw=%02X model=%d mode=%02X range=%02X contrast=%02X plane0=%d plane1=%d\n",
                    (unsigned)cpu.reg_pc.raw, (unsigned)cpu.reg_psw.raw, (int)cpu.memory_model,
                    (unsigned)mmu.ReadData(0xF031), (unsigned)mmu.ReadData(0xF030),
                    (unsigned)mmu.ReadData(0xF032), on0, on1);
            fprintf(stderr, "[stat] csr=%04X dsr=%02X sp=%04X code=", (unsigned)cpu.reg_csr.raw,
                    (unsigned)cpu.reg_dsr.raw, (unsigned)cpu.reg_sp.raw);
            for (int i = 0; i != 12; i += 2)
            {
                unsigned w = mmu.ReadCode(((cpu.reg_csr.raw & 0xFF) << 16) | ((cpu.reg_pc.raw + i) & 0xFFFE));
                fprintf(stderr, "%02X%02X", w & 0xFF, (w >> 8) & 0xFF);
            }
            fprintf(stderr, "\n");
        }
        else if (strcmp(cmd, "rd") == 0)
        {
            unsigned a = 0;
            sscanf(line, "%*s %x", &a);
            fprintf(stderr, "[rd] %05X = %02X\n", a, (unsigned)emu->chipset.mmu.ReadData(a));
        }
        else if (strcmp(cmd, "wr") == 0)
        {
            unsigned a = 0, v = 0;
            sscanf(line, "%*s %x %x", &a, &v);
            emu->chipset.mmu.WriteData(a, (uint8_t)v);
            fprintf(stderr, "[wr] %05X <- %02X\n", a, v);
        }
        else if (strcmp(cmd, "watch") == 0)
        {
            /* Run until execution enters a code bank the ROM does not own, then
             * print the path that led there (loops collapsed). */
            long n = 0;
            sscanf(line, "%*s %ld", &n);
            std::vector<std::pair<unsigned, unsigned>> path;
            unsigned last_csr = 0xFFFF, last_pc = 0xFFFF;
            for (long i = 0; i < n; ++i)
            {
                emu->Tick();
                unsigned csr = emu->chipset.cpu.reg_csr.raw & 0xFF;
                unsigned pc = emu->chipset.cpu.reg_pc.raw;
                if (csr == last_csr && pc == last_pc) continue;
                last_csr = csr; last_pc = pc;
                path.push_back(std::make_pair(csr, pc));
                if (path.size() > 48) path.erase(path.begin());
                bool mapped = csr == 0 || csr == 1 || csr == 2 || csr == 3 ||
                              csr == 4 || csr == 5 || csr == 7 || csr == 8;
                if (!mapped)
                {
                    fprintf(stderr, "[watch] left mapped ROM at tick %ld\n", i);
                    for (size_t k = 0; k != path.size(); ++k)
                        fprintf(stderr, "  %02X:%04X\n", path[k].first, path[k].second);
                    break;
                }
            }
        }
        else if (strcmp(cmd, "banks") == 0)
        {
            /* Report every code-bank switch, with a short run-up, to expose the
             * instruction that sent the CPU somewhere it should not be. */
            long n = 0;
            sscanf(line, "%*s %ld", &n);
            std::vector<std::pair<unsigned, unsigned>> path;
            unsigned last_csr = 0xFFFF, last_pc = 0xFFFF;
            int reports = 0;
            for (long i = 0; i < n && reports < 8; ++i)
            {
                emu->Tick();
                unsigned csr = emu->chipset.cpu.reg_csr.raw & 0xFF;
                unsigned pc = emu->chipset.cpu.reg_pc.raw;
                if (csr == last_csr && pc == last_pc) continue;
                path.push_back(std::make_pair(csr, pc));
                if (path.size() > 12) path.erase(path.begin());
                if (csr != last_csr && last_csr != 0xFFFF && (csr == 4 || csr == 6 || csr >= 9))
                {
                    fprintf(stderr, "[banks] tick %ld -> %02X:%04X  via", i, csr, pc);
                    for (size_t k = 0; k + 1 < path.size(); ++k)
                        fprintf(stderr, " %02X:%04X", path[k].first, path[k].second);
                    fprintf(stderr, "\n");
                    ++reports;
                }
                last_csr = csr; last_pc = pc;
            }
        }
        else if (strcmp(cmd, "regwatch") == 0)
        {
            /* Log every change of one memory-mapped byte, with the write site. */
            unsigned a = 0;
            long n = 0;
            sscanf(line, "%*s %x %ld", &a, &n);
            unsigned last = 0xFFFF;
            int cnt = 0;
            for (long i = 0; i < n && cnt < 64; ++i)
            {
                emu->Tick();
                unsigned v = emu->chipset.mmu.ReadData(a);
                if (v == last) continue;
                last = v;
                ++cnt;
                fprintf(stderr, "[reg] tick %ld %05X=%02X at %02X:%04X\n", i, a, v,
                        (unsigned)(emu->chipset.cpu.reg_csr.raw & 0xFF),
                        (unsigned)emu->chipset.cpu.reg_pc.raw);
            }
        }
        else if (strcmp(cmd, "dump") == 0)
        {
            /* Raw dump of a data address range, for finding shadow buffers. */
            unsigned a = 0;
            long len = 0;
            char path[400] = { 0 };
            sscanf(line, "%*s %x %ld %399s", &a, &len, path);
            FILE *fp = fopen(path, "wb");
            if (fp)
            {
                for (long i = 0; i < len; ++i)
                {
                    uint8_t v = emu->chipset.mmu.ReadData(a + i);
                    fwrite(&v, 1, 1, fp);
                }
                fclose(fp);
                fprintf(stderr, "[dump] %s %05X..%05lX\n", path, a, a + len);
            }
        }
        else if (strcmp(cmd, "hits") == 0)
        {
            /* Landmarks in the LCD driver, to see how far the ROM gets. */
            struct Target { unsigned csr, pc; const char *name; bool seen; };
            Target targets[] = {
                {0x00, 0x636C, "reset"},
                {0x02, 0x2F00E, "lcd_off_write"},
                {0x00, 0x7CEC, "lcd_on"},
                {0x02, 0x52B6, "lcd_on_gated"},
                {0x02, 0x2FFA2, "lcd_mode3"},
            };
            long n = 0;
            sscanf(line, "%*s %ld", &n);
            for (long i = 0; i < n; ++i)
            {
                /* pc/csr before Tick() is the instruction about to run */
                unsigned csr = emu->chipset.cpu.reg_csr.raw & 0xFF;
                unsigned pc = emu->chipset.cpu.reg_pc.raw;
                for (auto &t : targets)
                    if (!t.seen && csr == t.csr && pc == t.pc)
                    {
                        t.seen = true;
                        fprintf(stderr, "[hits] %s at tick %ld\n", t.name, i);
                    }
                if (i == 0 || i == 1)
                    fprintf(stderr, "[hits] sample %ld %02X:%04X\n", i, csr, pc);
                emu->Tick();
            }
            for (auto &t : targets)
                if (!t.seen) fprintf(stderr, "[hits] %s never reached\n", t.name);
        }
        else if (strcmp(cmd, "shot") == 0)
        {
            char path[400] = { 0 };
            sscanf(line, "%*s %399s", path);
            emu->Frame();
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

    stop_emu(emu);
    return 0;
}
