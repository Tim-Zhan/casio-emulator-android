/*
 * Stub standing in for Dear ImGui.
 *
 * emulator/Config/Config.hpp pulls in imgui.h only to hold an
 * ImFontGlyphRangesBuilder used by the debugger GUI's font atlas. The Android
 * build compiles the emulator core without the GUI, so the type just has to
 * exist; nothing ever calls into it.
 */
#ifndef CASIO_SHIM_IMGUI_H
#define CASIO_SHIM_IMGUI_H

struct ImFontGlyphRangesBuilder {
    void AddText(const char *) {}
    void AddRanges(const unsigned short *) {}
    void Clear() {}
};

#endif /* CASIO_SHIM_IMGUI_H */
