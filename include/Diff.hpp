#ifndef DIFF_HPP
#define DIFF_HPP

#include <string>
#include <vector>

namespace diffing
{
    // the diff as one op line per entry: context lines start with a space,
    // removals with '-', additions with '+'
    std::vector<std::string> split_view(const std::string &old_text, const std::string &new_text);

    // Line-based diff in a git-ish style: context lines are prefixed with a
    // space, removals with '-', additions with '+'. Returns an empty string
    // when the two buffers produce identical lines.
    std::string unified(const std::string &old_text, const std::string &new_text);
}

#endif
