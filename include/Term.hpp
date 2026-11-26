#ifndef MYGIT_TERM_HPP
#define MYGIT_TERM_HPP

// ANSI colors, used only when stdout is an interactive terminal. Pipes and
// CI logs stay plain, and MYGIT_COLOR=always|never overrides the detection
// (handy for capturing colored output or silencing it inside tests).
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace term
{
    inline bool stdout_is_tty()
    {
#ifdef _WIN32
        return _isatty(_fileno(stdout)) != 0;
#else
        return isatty(fileno(stdout)) != 0;
#endif
    }

    inline bool color_enabled()
    {
        const char *mode = getenv("MYGIT_COLOR");
        if (mode && strcmp(mode, "always") == 0)
            return true;
        if (mode && strcmp(mode, "never") == 0)
            return false;
        return stdout_is_tty();
    }

    // each helper re-checks the flag so callers stay terse
    inline const char *paint(const char *code)
    {
        return color_enabled() ? code : "";
    }

    inline const char *reset()  { return paint("\033[0m"); }
    inline const char *red()    { return paint("\033[31m"); }
    inline const char *green()  { return paint("\033[32m"); }
    inline const char *yellow() { return paint("\033[33m"); }
    inline const char *cyan()   { return paint("\033[36m"); }
    inline const char *bold()   { return paint("\033[1m"); }
}

#endif
