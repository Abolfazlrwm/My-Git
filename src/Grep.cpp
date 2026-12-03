// The grep engine and its command layer. The search is deliberately
// plain: a fixed-string substring match over the bytes of every tracked
// file in the working tree. The index decides what "tracked" means, so
// ignored and untracked files are out of the picture by construction and
// a path deleted from disk has nothing to search. Lines are counted the
// same way Diff, Merge and Blame count them: split on '\n', no phantom
// line after a trailing newline, a final unterminated chunk still counts.
#include "Grep.hpp"
#include "MyGit.hpp"
#include "Term.hpp"

#include <iostream>
#include <map>

using namespace std;

namespace grepping
{
    std::vector<Hit> search(const std::string &path,
                            const std::string &content,
                            const std::string &needle)
    {
        std::vector<Hit> hits;
        if (needle.empty())
            return hits;

        // a NUL byte anywhere means binary: one verdict for the file when
        // the bytes hold the needle, then stop - no line splitting, no
        // raw dump into the terminal
        if (content.find('\0') != string::npos)
        {
            if (content.find(needle) != string::npos)
                hits.push_back({path, 0, "", true});
            return hits;
        }

        size_t start = 0;
        int line_no = 1;
        while (start < content.size())
        {
            const size_t eol = content.find('\n', start);
            const size_t end = (eol == string::npos) ? content.size() : eol;
            const string line = content.substr(start, end - start);
            if (line.find(needle) != string::npos)
                hits.push_back({path, line_no, line, false});
            if (eol == string::npos)
                break;
            start = eol + 1;
            ++line_no;
        }
        return hits;
    }

    // paint every occurrence of the needle inside one line. With colors
    // off (pipes, tests) the text returns untouched, so the plain
    // path:line:text shape stays machine-readable
    string paint_line(const string &text, const string &needle)
    {
        if (!term::color_enabled() || needle.empty())
            return text;
        string out;
        size_t pos = 0;
        for (;;)
        {
            const size_t at = text.find(needle, pos);
            if (at == string::npos)
            {
                out += text.substr(pos);
                break;
            }
            out += text.substr(pos, at - pos);
            out += string(term::bold()) + needle + term::reset();
            pos = at + needle.size();
        }
        return out;
    }
}

// -----------------------------------------------------------------------
// the command layer: guards, the index walk, presentation
// -----------------------------------------------------------------------
bool MyGit::grep(const string &pattern, const string &prefix)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }
    if (pattern.empty())
    {
        cerr << "error: an empty pattern matches every line; "
             << "give some text to look for." << endl;
        return false;
    }

    // the index is the source of truth, and std::map hands the paths
    // already sorted, so output order is stable across platforms
    const map<string, string> index = load_index();
    bool found = false;
    for (const auto &entry : index)
    {
        // a literal path prefix ('src/', 'docs/') narrows the walk; a
        // path shorter than the prefix simply cannot start with it
        if (!prefix.empty() &&
            entry.first.compare(0, prefix.size(), prefix) != 0)
            continue;

        // the working tree is what gets searched: a tracked path deleted
        // from disk (the deletion not staged yet) has no bytes to look
        // into and is skipped without a word
        if (!file_exists(entry.first))
            continue;

        const string content = read_file(entry.first);
        for (const grepping::Hit &hit :
             grepping::search(entry.first, content, pattern))
        {
            found = true;
            if (hit.binary)
            {
                cout << "Binary file " << hit.path << " matches" << endl;
                continue;
            }
            cout << term::cyan() << hit.path << term::reset() << ":"
                 << term::yellow() << hit.line_no << term::reset() << ":"
                 << grepping::paint_line(hit.text, pattern) << endl;
        }
    }

    // the scriptable contract: 0 when something matched (a binary verdict
    // counts), 1 when the walk came back empty
    return found;
}
