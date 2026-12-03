// Rename detection for the merge engine, git-style but deliberately
// small: a file that vanished on one side pairs with a file that appeared
// on the same side when their line sets overlap enough. The score is
// 2*common/(a+b) over the line-level LCS with identical contents scoring a
// flat 100, and the 50 threshold is git's default similarity index. The
// pairing is greedy and one-to-one, so a rename stays a rename: the
// strongest candidate wins and no path is claimed twice. Past the LCS
// budget the detector only pairs exact copies, mirroring how diff degrades
// honestly instead of guessing.
#include "Renames.hpp"

#include <algorithm>
#include <cstddef>
#include <map>
#include <vector>

namespace renaming
{
    namespace
    {
        // the same splitter Merge.cpp uses, so a line means the same thing
        // in both engines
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

        // similarity 0..100 between two file contents, git's
        // 200*common/(a+b) shape over the line-level LCS
        int similarity(const std::string &a, const std::string &b)
        {
            if (a == b)
                return 100; // identical, always a rename
            const std::vector<std::string> la = split_lines(a);
            const std::vector<std::string> lb = split_lines(b);
            if (la.empty() || lb.empty())
                return 0; // an emptied file is a delete, not a rename
            // same budget diff and merge enforce: past it, refuse to guess
            if (la.size() * lb.size() > 16'000'000)
                return 0;

            // classic LCS over lines, one rolling row
            std::vector<std::size_t> dp(lb.size() + 1, 0);
            for (std::size_t i = 1; i <= la.size(); ++i)
            {
                std::size_t diag = 0; // dp[i-1][j-1]
                for (std::size_t j = 1; j <= lb.size(); ++j)
                {
                    const std::size_t up = dp[j]; // dp[i-1][j]
                    if (la[i - 1] == lb[j - 1])
                        dp[j] = diag + 1;
                    else
                        dp[j] = std::max(dp[j], dp[j - 1]);
                    diag = up;
                }
            }
            const std::size_t common = dp[lb.size()];
            return static_cast<int>(200 * common / (la.size() + lb.size()));
        }
    }

    std::vector<Pair> detect(
        const std::vector<std::pair<std::string, std::string>> &removed,
        const std::vector<std::pair<std::string, std::string>> &added)
    {
        struct Candidate
        {
            int score;
            std::string from;
            std::string to;
        };

        std::vector<Candidate> candidates;
        for (const auto &old_item : removed)
        {
            for (const auto &new_item : added)
            {
                const int score = similarity(old_item.second, new_item.second);
                if (score >= 50)
                    candidates.push_back({score, old_item.first, new_item.first});
            }
        }

        // strongest first; ties settle on the names so two runs over the
        // same trees always pair the same way
        std::sort(candidates.begin(), candidates.end(),
                  [](const Candidate &a, const Candidate &b)
                  {
                      if (a.score != b.score)
                          return a.score > b.score;
                      if (a.from != b.from)
                          return a.from < b.from;
                      return a.to < b.to;
                  });

        std::map<std::string, bool> used_from, used_to;
        std::vector<Pair> pairs;
        for (const Candidate &c : candidates)
        {
            if (used_from.count(c.from) || used_to.count(c.to))
                continue;
            used_from[c.from] = true;
            used_to[c.to] = true;
            pairs.push_back({c.from, c.to});
        }

        // deterministic order for the caller's consumption
        std::sort(pairs.begin(), pairs.end(),
                  [](const Pair &a, const Pair &b)
                  { return a.from < b.from; });
        return pairs;
    }
}
