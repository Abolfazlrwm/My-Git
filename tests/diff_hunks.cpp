#include "Diff.hpp"

#include <iostream>
#include <limits>
#include <string>

int main()
{
    struct Example
    {
        std::string before;
        std::string after;
        std::size_t context;
        std::string header;
    };

    const std::string base = "a\nb\nc\n";
    const std::string inserted = "a\nb\nnew\nc\n";
    const std::string appended = base + "new\n";
    const Example cases[] = {
        {base, inserted, 0, "@@ -2,0 +3 @@"},
        {inserted, base, 0, "@@ -3 +2,0 @@"},
        {base, appended, 0, "@@ -3,0 +4 @@"},
        {appended, base, 0, "@@ -4 +3,0 @@"},
        {"", base, 0, "@@ -0,0 +1,3 @@"},
        {base, "", 0, "@@ -1,3 +0,0 @@"},
        {base, inserted, 1, "@@ -2,2 +2,3 @@"},
        {base, inserted, std::numeric_limits<std::size_t>::max(), "@@ -1,3 +1,4 @@"},
    };

    for (const auto &example : cases)
    {
        const auto edits = diffing::hunks(example.before, example.after, example.context);
        if (edits.size() != 1 || diffing::hunk_header(edits.front()) != example.header)
        {
            std::cerr << "Expected a single hunk: " << example.header << '\n';
            return 1;
        }
    }
    return 0;
}
