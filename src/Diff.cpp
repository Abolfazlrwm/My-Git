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

    std::vector<Hunk> hunks(const std::string &old_text, const std::string &new_text,
                            size_t context)
    {
        std::vector<std::string> ops = split_view(old_text, new_text);
        if (ops.empty())
            return {};

        const size_t nops = ops.size();
        // More context than operations cannot add lines. Bound it before
        // computing the hunk edges so a wide request cannot wrap size_t.
        context = std::min(context, nops);

        // per-op line numbers: '+' consumes only new-file lines, '-' only
        // old-file ones, context consumes both; the counters record where
        // each op sits in its file, which the headers are built from
        std::vector<size_t> old_no(nops), new_no(nops);
        size_t o = 0, n = 0;
        for (size_t k = 0; k < nops; ++k)
        {
            const char tag = ops[k][0];
            if (tag == ' ')
            {
                old_no[k] = ++o;
                new_no[k] = ++n;
            }
            else if (tag == '-')
            {
                old_no[k] = ++o;
                new_no[k] = n;
            }
            else
            {
                old_no[k] = o;
                new_no[k] = ++n;
            }
        }

        // walk edit to edit, extending each hunk while the next edit sits
        // within 2*context unchanged lines (git merges hunks whose context
        // would touch), then widen the run by `context` lines per side
        std::vector<Hunk> result;
        size_t e = 0;
        while (e < nops)
        {
            if (ops[e][0] == ' ')
            {
                ++e;
                continue;
            }

            size_t run_end = e;
            size_t gap = 0; // unchanged lines seen since the last edit
            for (size_t f = e + 1; f < nops; ++f)
            {
                if (ops[f][0] == ' ')
                {
                    ++gap;
                    continue;
                }
                if (gap > 2 * context)
                    break;
                gap = 0;
                run_end = f;
            }

            const size_t begin = e > context ? e - context : 0;
            const size_t end = run_end + 1 + context < nops ? run_end + 1 + context : nops;

            Hunk h;
            bool have_old = false, have_new = false;
            for (size_t k = begin; k < end; ++k)
            {
                h.lines.push_back(ops[k]);
                const char tag = ops[k][0];
                if (tag == '+')
                {
                    ++h.new_count;
                }
                else if (tag == '-')
                {
                    ++h.old_count;
                }
                else
                {
                    ++h.old_count;
                    ++h.new_count;
                }
                if (tag != '+' && !have_old)
                {
                    h.old_start = old_no[k];
                    have_old = true;
                }
                if (tag != '-' && !have_new)
                {
                    h.new_start = new_no[k];
                    have_new = true;
                }
            }
            // A zero-count range anchors immediately before the edit. The
            // untouched side's counter already holds that line number, which
            // is zero only when the edit starts at the beginning of a file.
            if (!have_old)
                h.old_start = old_no[begin];
            if (!have_new)
                h.new_start = new_no[begin];
            result.push_back(h);

            e = end; // the next hunk starts after this one's trailing context
        }

        return result;
    }

    std::string hunk_header(const Hunk &hunk)
    {
        std::string out = "@@ -";
        out += std::to_string(hunk.old_start);
        if (hunk.old_count != 1)
        {
            out += ',';
            out += std::to_string(hunk.old_count);
        }
        out += " +";
        out += std::to_string(hunk.new_start);
        if (hunk.new_count != 1)
        {
            out += ',';
            out += std::to_string(hunk.new_count);
        }
        out += " @@";
        return out;
    }

    std::string unified(const std::string &old_text, const std::string &new_text)
    {
        std::string out;
        for (const Hunk &h : hunks(old_text, new_text))
        {
            out += hunk_header(h);
            out += '\n';
            for (const std::string &line : h.lines)
            {
                out += line;
                out += '\n';
            }
        }
        return out;
    }
}
