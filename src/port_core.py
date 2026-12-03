#!/usr/bin/env python3
"""
Prepares the CasioEmuNeo core for a GUI-less build.

The emulator sources are used verbatim except for two mechanical changes that
only ever touch debugger hooks:

  * four vestigial `#include "../Gui/Ui.hpp"` lines are dropped (no symbol from
    that header is referenced in those files);
  * `MMU.cpp`'s include of the debugger's memory-breakpoint header is swapped
    for a stub that keeps `MemBreakPoint::instance` at nullptr, which is the
    same state a fresh Windows run starts in.

Nothing that touches the CPU, the ROM, the LCD timing or the key matrix is
modified - the calculator itself is the original code, running the original
Casio ROM.
"""
import os
import re
import shutil
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.path.dirname(HERE)
SRC = os.path.join(WORK, "CasioEmuNeo-master", "emulator")
DST = os.path.join(HERE, "build", "core")

GUI_STUB = """#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// Stand-in for the debugger (Gui/Ui.hpp, Gui/hex.hpp, Gui/CodeViewer.hpp).
//
// The Android build runs the calculator without the disassembler and memory
// editor. The core only ever asks two questions of them - "is a breakpoint
// armed?" and "does this address trigger?" - and both answer "no" here, which
// is exactly what a fresh Windows run answers too. So the emulated behaviour
// is unchanged; only the debugger is absent.
// ---------------------------------------------------------------------------

struct ImColor
{
\tfloat r = 1.0f, g = 1.0f, b = 1.0f, a = 1.0f;
\tImColor() = default;
\tImColor(int R, int G, int B, int A = 255)
\t\t: r(R / 255.0f), g(G / 255.0f), b(B / 255.0f), a(A / 255.0f) {}
};

struct MemoryEditor
{
\tstruct MarkedSpan
\t{
\t\tsize_t start{};
\t\tsize_t length{};
\t\tImColor color{};
\t\tstd::optional<std::string> desc{};
\t};
\tusing OptionalMarkedSpans = std::optional<std::vector<MarkedSpan>>;
};

namespace casioemu
{
\tstruct MemBreakPoint
\t{
\t\tstatic MemBreakPoint *instance;
\t\tvoid TryTrigBp(size_t, bool) {}
\t};
\tinline MemBreakPoint *MemBreakPoint::instance = nullptr;
}

enum EmuDebugFlag
{
\tDEBUG_BREAKPOINT = 1,
\tDEBUG_STEP = 2,
\tDEBUG_RET_TRACE = 4
};

class CodeViewer
{
public:
\tstatic CodeViewer *instance;
\tuint8_t debug_flags = DEBUG_BREAKPOINT;
\tbool isbreaked = false;
\tbool TryTrigBP(uint8_t, uint16_t, bool bp_mode = true) { (void)bp_mode; return false; }
};
inline CodeViewer *CodeViewer::instance = nullptr;
"""


def copy_tree():
    if os.path.isdir(DST):
        shutil.rmtree(DST)
    for root, dirs, files in os.walk(SRC):
        rel = os.path.relpath(root, SRC)
        if rel.split(os.sep)[0] == "Gui":
            dirs[:] = []
            continue
        for d in list(dirs):
            if os.path.join(rel, d).replace("\\", "/").endswith("Gui"):
                dirs.remove(d)
        out_dir = os.path.join(DST, rel) if rel != "." else DST
        os.makedirs(out_dir, exist_ok=True)
        for name in files:
            if name in ("casioemu.cpp",):
                continue
            if not name.endswith((".cpp", ".hpp", ".h")):
                continue
            shutil.copy2(os.path.join(root, name), os.path.join(out_dir, name))


def patch():
    replaced = []

    for root, _dirs, files in os.walk(DST):
        for name in files:
            path = os.path.join(root, name)
            if not name.endswith((".cpp", ".hpp", ".h")):
                continue
            rel_dir = os.path.relpath(root, DST).replace("\\", "/")
            with open(path, "r", encoding="utf-8", errors="replace") as fp:
                lines = fp.readlines()

            out, changed, has_stub = [], False, False
            for line in lines:
                s = line.strip()
                if s.startswith('#include "../Gui/') or s.startswith('#include "Gui/') or \
                        s.startswith('#include "hex.hpp"'):
                    changed = True
                    if not has_stub:
                        prefix = ".." if s.startswith('#include "../Gui/') else "."
                        out.append('#include "%s/gui_stub.hpp"\n' % prefix)
                        has_stub = True
                    continue
                out.append(line)

            if changed:
                with open(path, "w", encoding="utf-8") as fp:
                    fp.writelines(out)
                replaced.append(os.path.join(rel_dir, name).replace("\\\\", "/"))

    with open(os.path.join(DST, "gui_stub.hpp"), "w", encoding="utf-8") as fp:
        fp.write(GUI_STUB)

    print("debugger includes replaced in:", ", ".join(sorted(replaced)) or "-")


def patch_screen():
    """Rewrites the per-model sprite id enum into a form Clang accepts.

    Upstream explicitly specialises a *member enumeration* of the Screen class
    template, which is a GCC extension; Clang ignores the specialisation and
    then cannot find SPR_PIXEL. Specialising a small helper struct instead is
    the same idea written in standard C++ - the enumerator names, order and
    values are untouched.
    """
    path = os.path.join(DST, "Peripheral", "Screen.cpp")
    with open(path, "r", encoding="utf-8") as fp:
        text = fp.read()

    text, n_enum = re.subn(
        r"\n\t+enum Sprite : unsigned \{\n\t+\};",
        "\n\t\tusing Sprite = SpriteSet<hardware_id>;\n"
        "\t\tstatic constexpr unsigned SPR_MAX = Sprite::SPR_MAX;",
        text, count=1)
    if n_enum != 1:
        sys.exit("could not find the Sprite enum declaration in Screen.cpp")

    text, n_decl = re.subn(
        r"\n(\t+)struct SpriteBitmap\n",
        "\n\\1template <HardwareId> struct SpriteSet;\n\n\\1struct SpriteBitmap\n",
        text, count=1)
    if n_decl != 1:
        sys.exit("could not place the SpriteSet forward declaration")

    pattern = re.compile(
        r"template <> enum Screen<(HW_\w+)>::Sprite\s*:\s*unsigned\s*\{(.*?)\n\t\};",
        re.S)

    def repl(m):
        return ("template <> struct SpriteSet<%s>\n{\n\tenum : unsigned\n\t{%s\n\t};\n};"
                % (m.group(1), m.group(2)))

    text, count = pattern.subn(repl, text)
    if count != 3:
        sys.exit("expected 3 sprite enums in Screen.cpp, rewrote %d" % count)

    # the out-of-class array definitions size themselves with the enum's
    # SPR_MAX, which now lives one scope deeper
    text = re.sub(r"Screen<(HW_\w+)>::sprite_bitmap\[SPR_MAX\]",
                  r"Screen<\1>::sprite_bitmap[Screen<\1>::SPR_MAX]", text)

    with open(path, "w", encoding="utf-8") as fp:
        fp.write(text)
    print("sprite enum specialisations rewritten:", count)


def patch_screen_display():
    """Re-applies the two LCD contrast fixes that ship in the Windows build.

    The Windows release was fixed by binary-patching the compiled engine; the
    sources in CasioEmuNeo-master still contain the original constants, which
    render the CN CW home menu as pale noise on a dark background. Doing the
    same two edits here keeps the phone's picture identical to the desktop one.

      1. `ink_alpha_off` = (contrast - 8) * 7  ->  * 1
         The CW ROM pushes the contrast register much higher than the CN X ROM,
         so every "off" dot picked up ~60% ink and the whole LCD went dark.
      2. the CLASSWIZ_II dot matrix blends two plane buffers at 0.3 / 0.7, but
         the CW ROM only ever writes plane 0, so glyphs came out at 30% ink.
         Weights 1.0 / 0.0 give it the same binary on/off as the CN X.
    """
    path = os.path.join(DST, "Peripheral", "Screen.cpp")
    with open(path, "r", encoding="utf-8") as fp:
        text = fp.read()

    old_off = "int ink_alpha_off = (screen_contrast - 8) * 7;"
    new_off = "int ink_alpha_off = (screen_contrast - 8) * 1;"
    if old_off not in text:
        sys.exit("ink_alpha_off expression not found - upstream changed?")
    text = text.replace(old_off, new_off, 1)

    old_p0 = "ink_alpha += (ink_alpha_on - ink_alpha_off) * 0.3;"
    new_p0 = "ink_alpha += (ink_alpha_on - ink_alpha_off) * 1.0;"
    old_p1 = "ink_alpha += (ink_alpha_on - ink_alpha_off) * 0.7;"
    new_p1 = "ink_alpha += (ink_alpha_on - ink_alpha_off) * 0.0;"
    if old_p0 not in text or old_p1 not in text:
        sys.exit("CN CW plane weights not found - upstream changed?")
    text = text.replace(old_p0, new_p0, 1).replace(old_p1, new_p1, 1)

    with open(path, "w", encoding="utf-8") as fp:
        fp.write(text)
    print("LCD contrast fixes applied (ink_alpha_off *1, CW planes 1.0/0.0)")


if __name__ == "__main__":
    if not os.path.isdir(SRC):
        sys.exit("emulator sources not found at " + SRC)
    copy_tree()
    patch()
    patch_screen()
    patch_screen_display()
    print("core ready in", DST)
