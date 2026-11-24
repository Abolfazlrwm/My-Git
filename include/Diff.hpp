#ifndef DIFF_HPP
#define DIFF_HPP

#include <string>

namespace diffing
{
    // Line-based diff in a git-ish style: context lines are prefixed with a
    // space, removals with '-', additions with '+'. Returns an empty string
    // when the two buffers produce identical lines.
    std::string unified(const std::string &old_text, const std::string &new_text);
}

#endif
