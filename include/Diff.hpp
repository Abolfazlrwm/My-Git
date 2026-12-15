#ifndef DIFF_HPP
#define DIFF_HPP

#include <cstddef>
#include <string>
#include <vector>

namespace diffing
{
    // one grouped block of the diff: the '@@ -a,b +c,d @@' numbers plus the
    // prefixed lines inside it (context ' ', removal '-', addition '+')
    struct Hunk
    {
        std::size_t old_start = 0;
        std::size_t old_count = 0;
        std::size_t new_start = 0;
        std::size_t new_count = 0;
        std::vector<std::string> lines;
    };

    // the diff as one op line per entry: context lines start with a space,
    // removals with '-', additions with '+'
    std::vector<std::string> split_view(const std::string &old_text, const std::string &new_text);

    // the same line diff grouped the way git prints it: up to `context`
    // unchanged lines around each edit, edits separated by at most
    // 2*context unchanged lines land in one hunk, and every hunk carries
    // a '@@ -a,b +c,d @@' header counting from 1
    std::vector<Hunk> hunks(const std::string &old_text, const std::string &new_text,
                            std::size_t context = 3);

    // the '@@ -a,b +c,d @@' header of a hunk, with git's convention that a
    // count of one is left out ('@@ -3 +3,2 @@') and an empty side points
    // at the preceding line ('@@ -2,0 +3 @@' inserts after the second line)
    std::string hunk_header(const Hunk &hunk);

    // Line-based diff in a git-ish style: hunks with '@@' headers joined
    // as plain text. Returns an empty string when the two buffers produce
    // identical lines.
    std::string unified(const std::string &old_text, const std::string &new_text);
}

#endif
