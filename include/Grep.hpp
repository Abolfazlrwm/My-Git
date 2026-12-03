#ifndef MYGIT_GREP_HPP
#define MYGIT_GREP_HPP

#include <string>
#include <vector>

namespace grepping
{
    // one reported hit. For a text file every match is a whole line:
    // `path`, the 1-based `line_no` and the line's bytes without its
    // newline. For a binary file the engine reports the path once with
    // `binary` set and no line text - grep never dumps opaque bytes.
    struct Hit
    {
        std::string path;
        int line_no;
        std::string text;
        bool binary;
    };

    // literal fixed-string search over one file's bytes. The pattern is a
    // plain substring, never a regex, so matching is std::string::find and
    // nothing else - the tool stays dependency-free and the semantics stay
    // predictable: case-sensitive, every occurrence per line collapses to
    // one reported line, and a file holding a NUL byte anywhere counts as
    // binary (one verdict for the whole file, not per-line noise).
    std::vector<Hit> search(const std::string &path,
                            const std::string &content,
                            const std::string &needle);
}

#endif
