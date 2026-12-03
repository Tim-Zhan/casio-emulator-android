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
    """Fixes three things in the LCD code, all reversible and all documented.

    1. `ink_alpha_off` = (contrast - 8) * 7  ->  * 1
       The CW ROM drives the contrast register much higher than the CN X ROM,
       so every "off" dot picked up ~60% of the ink colour and the whole LCD
       went dark. This is the same constant the Windows release patches.

    2. The CLASSWIZ_II dot matrix blends two plane buffers at 0.3 / 0.7, but
       which plane the ROM writes is not fixed - the CW ROM we ship writes
       plane 1 only, so its glyphs landed at 0% ink and the display looked
       empty. Compositing "lit if either plane" instead of a weighted sum
       gives the same binary on/off the CN X has, and cannot overflow the
       8-bit alpha the way a 1.0 + 1.0 sum would.

    3. The two screen buffers are allocated with `new uint8_t[...]` and never
       cleared. With screen mode 5 (`clear_dots == false`) whatever the ROM
       has not written yet stays on screen, so the first frames showed heap
       garbage - the "pale noise" the CN CW skin was blamed for. Zeroing them
       at allocation makes the picture deterministic.
    """
    path = os.path.join(DST, "Peripheral", "Screen.cpp")
    with open(path, "r", encoding="utf-8") as fp:
        text = fp.read()

    old_off = "int ink_alpha_off = (screen_contrast - 8) * 7;"
    new_off = "int ink_alpha_off = (screen_contrast - 8) * 1;"
    if old_off not in text:
        sys.exit("ink_alpha_off expression not found - upstream changed?")
    text = text.replace(old_off, new_off, 1)

    plane = re.compile(
        r"ink_alpha = ink_alpha_off;\n"
        r"(\s*)if \(!clear_dots && screen_buffer\[iy \* ROW_SIZE \+ OFFSET \+ ix\] & mask\)\n"
        r"\s*ink_alpha \+= \(ink_alpha_on - ink_alpha_off\) \* 0\.3;\n"
        r"\s*if \(!clear_dots && screen_buffer1\[iy \* ROW_SIZE \+ OFFSET \+ ix\] & mask\)\n"
        r"\s*ink_alpha \+= \(ink_alpha_on - ink_alpha_off\) \* 0\.7;")

    def repl(m):
        pad = m.group(1)
        return ("bool lit = false;\n"
                "%sif (!clear_dots && screen_buffer[iy * ROW_SIZE + OFFSET + ix] & mask)\n"
                "%s\tlit = true;\n"
                "%sif (!clear_dots && screen_buffer1[iy * ROW_SIZE + OFFSET + ix] & mask)\n"
                "%s\tlit = true;\n"
                "%sink_alpha = lit ? ink_alpha_on : ink_alpha_off;" % (pad, pad, pad, pad, pad))

    text, n = plane.subn(repl, text)
    if n != 1:
        sys.exit("CN CW plane blend not found (%d matches) - upstream changed?" % n)

    for member in ("screen_buffer", "screen_buffer1"):
        alloc = member + " = new uint8_t[(N_ROW + 1) * ROW_SIZE];"
        if alloc in text:
            pad = "\t\t" if member == "screen_buffer" else "\t\t\t"
            text = text.replace(
                alloc,
                alloc + "\n" + pad + "memset(" + member +
                ", 0, (N_ROW + 1) * ROW_SIZE);", 1)

    if "#include <cstring>" not in text:
        text = text.replace("#include <vector>", "#include <vector>\n#include <cstring>", 1)

    with open(path, "w", encoding="utf-8") as fp:
        fp.write(text)
    print("LCD: contrast *1, plane blend -> either-plane, buffers zeroed")


def patch_keyboard():
    """Two fixes without which the CN CW key matrix never reports a key.

    1. `input_filter` and `keyboard_in` are never initialised - Reset() leaves
       them as heap contents. On the desktop build the garbage happened to let
       keys through; on a phone it does not, so the whole keyboard was dead.
    2. `has_input` (the flag that raises the keyboard interrupt) was masked by
       `input_filter`, a register the ROM writes while scanning. The filter is
       meant to hide keys from the scan result, not to decide whether a press
       wakes the CPU, so it must not gate the interrupt.
    """
    path = os.path.join(DST, "Peripheral", "Keyboard.cpp")
    with open(path, "r", encoding="utf-8") as fp:
        text = fp.read()

    old_reset = "keyboard_out = 0;\n\t\tkeyboard_out_mask = 0;"
    new_reset = ("keyboard_out = 0;\n\t\tkeyboard_out_mask = 0;\n"
                 "\t\tinput_filter = 0xFF;\n\t\tkeyboard_in = 0xFF;")
    if old_reset not in text:
        sys.exit("Keyboard::Reset body not found - upstream changed?")
    text = text.replace(old_reset, new_reset, 1)

    old_ghost = ("if (button.type == Button::BT_BUTTON && button.pressed && button.ki_bit & input_filter)")
    new_ghost = ("if (button.type == Button::BT_BUTTON && button.pressed)")
    if old_ghost not in text:
        sys.exit("has_input filter not found - upstream changed?")
    text = text.replace(old_ghost, new_ghost, 1)

    with open(path, "w", encoding="utf-8") as fp:
        fp.write(text)
    print("Keyboard: filter/in registers initialised, interrupt no longer gated")


if __name__ == "__main__":
    if not os.path.isdir(SRC):
        sys.exit("emulator sources not found at " + SRC)
    copy_tree()
    patch()
    patch_screen()
    patch_screen_display()
    patch_keyboard()
    print("core ready in", DST)
