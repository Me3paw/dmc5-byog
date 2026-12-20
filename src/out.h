#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static void say(const char *s) {
    DWORD written;
    DWORD n = 0;
    while (s[n]) ++n;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, n, &written, NULL);
}

static void value(const char *s, DWORD v) {
    char buf[12] = "0x00000000\n";
    for (int i = 9; i >= 2; --i, v >>= 4)
        buf[i] = "0123456789abcdef"[v & 15];
    say(s);
    say(buf);
}

static void fail(const char *step, DWORD code) {
    say("HOM25 FAIL ");
    value(step, code);
    ExitProcess(1);
}
