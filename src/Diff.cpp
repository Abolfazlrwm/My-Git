#include "Diff.hpp"

#include <vector>
#include <algorithm> // std::max, pulled in transitively by g++ but not by msvc

namespace diffing
{
    namespace
    {
        std::vector<std::string> split_lines(const std::string &text)
        {
            std::vector<std::string> lines;
            std::string current;
            for (char c : text)
            {
                if (c == '\n')
                {
                    lines.push_back(current);
                    current.clear();
                }
                else
                {
                    current.push_back(c);
                }
            }
            if (!current.empty())
                lines.push_back(current);
            return lines;
        }

        // classic LCS dynamic programming table; small files only,
        // the cell count is capped by the caller
        std::vector<std::vector<int>> lcs_table(const std::vector<std::string> &a,
                                                const std::vector<std::string> &b)
        {
            std::vector<std::vector<int>> dp(a.size() + 1, std::vector<int>(b.size() + 1, 0));
            for (size_t i = a.size(); i-- > 0;)
                for (size_t j = b.size(); j-- > 0;)
                    dp[i][j] = (a[i] == b[j]) ? dp[i + 1][j + 1] + 1
                                              : std::max(dp[i + 1][j], dp[i][j + 1]);
            return dp;
        }
    }

    std::vector<std::string> split_view(const std::string &old_text, const std::string &new_text)
    {
        if (old_text == new_text)
            return {};

        std::vector<std::string> a = split_lines(old_text);
        std::vector<std::string> b = split_lines(new_text);

        // guard against quadratic blow-up: ~4000 lines squared is the ceiling
        if (a.size() * b.size() > 16'000'000)
            return {"(file too large to diff line-by-line yet)"};

        std::vector<std::vector<int>> dp = lcs_table(a, b);

        // dp[i][j] holds the LCS of a[i..] and b[j..], so walk forward:
        // matching heads become context, otherwise follow the larger subproblem
        std::vector<std::string> ops;
        size_t i = 0, j = 0;
        while (i < a.size() && j < b.size())
        {
            if (a[i] == b[j])
            {
                ops.push_back(" " + a[i]);
                ++i;
                ++j;
            }
            else if (dp[i + 1][j] >= dp[i][j + 1])
            {
                ops.push_back("-" + a[i]);
                ++i;
            }
            else
            {
                ops.push_back("+" + b[j]);
                ++j;
            }
        }
        while (i < a.size())
        {
            ops.push_back("-" + a[i]);
            ++i;
        }
        while (j < b.size())
        {
            ops.push_back("+" + b[j]);
            ++j;
        }

        return ops;
    }

    std::string unified(const std::string &old_text, const std::string &new_text)
    {
        std::vector<std::string> ops = split_view(old_text, new_text);
        std::string out;
        for (const std::string &op : ops)
            out += op + "\n";
        return out;
    }
}
