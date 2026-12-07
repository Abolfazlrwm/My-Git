#include "MyGit.hpp"
#include "version.hpp"
#include <iostream>
#include <string>

using namespace std;

void print_help()
{
    cout << "MyGit v" << mygit::VERSION << " - a tiny version control system\n\n";
    cout << "Usage: mygit <command> [<args>]\n\n";
    cout << "Commands:\n";
    cout << "  init                  create an empty repository (.mygit/)\n";
    cout << "  verify-store          check stored object and commit integrity (read-only)\n";
    cout << "  clone <src> [dst]     copy an existing MyGit repository locally\n";
    cout << "  add <path>...         stage files; directories recurse, '.' stages all\n";
    cout << "  commit -m <message>   snapshot the staging area\n";
    cout << "  log [--oneline] [-n N] [ref]   history from HEAD or ref, newest first\n";
    cout << "  diff [--staged] [ref] [ref]   worktree/index vs a ref, or ref vs ref\n";
    cout << "  blame <file> [rev]    who last touched each line, with merge-aware attribution\n";
    cout << "  show <hash|tag>       inspect a single commit\n";
    cout << "  status                show staged, unstaged and untracked changes\n";
    cout << "  branch [name]         list branches, or create one\n";
    cout << "  checkout <name|hash>  switch to a branch/tag/remote ref, or detach at\n"
         << "                        a commit\n";
    cout << "  checkout -b <name>    create a branch at HEAD and switch to it\n";
    cout << "  merge <ref>           merge a branch, tag, remote-tracking ref or\n"
         << "                        commit id (three-way on divergence)\n";
    cout << "  merge --abort         back out of a conflicted merge\n";
    cout << "  revert <hash|tag>     inverse commit that undoes one change\n";
    cout << "  revert -m 1 <hash>    revert one parent line of a merge commit\n";
    cout << "  cherry-pick <hash>    reapply one commit's change on top of HEAD\n";
    cout << "  cherry-pick --abort   back out of a conflicted cherry-pick\n";
    cout << "  grep <pattern> [pre]  literal search over tracked files, path:line:text\n";
    cout << "  tag [name [hash]]     list tags, or tag a commit\n";
    cout << "  tag -d <name>         delete a tag\n";
    cout << "  remote add <n> <path> register a local repository as a remote\n";
    cout << "  remote [-v]           list configured remotes (-v with paths)\n";
    cout << "  remote remove <name>  forget a remote and its tracking refs\n";
    cout << "  push <remote> [ref]   move a branch or tag out (fast-forward only)\n";
    cout << "  fetch [remote]        copy the remote's objects and branch tips in\n";
    cout << "  pull <remote> [br]    fetch, then merge the remote branch into HEAD\n";
    cout << "  cat-file <hash>       dump a raw object or commit record\n";
    cout << "  restore <file>        discard unstaged edits, back to HEAD's content\n";
    cout << "  restore --staged <f>  unstage: index entry back to HEAD, tree untouched\n";
    cout << "  rm [--cached] <file>  remove a file, staging the deletion\n";
    cout << "  stash                 park tracked changes; pop|apply|list|drop them\n";
    cout << "  help                  show this message\n";
    cout << "  version               print the version\n\n";
    cout << "Respects .mygitignore; runs .mygit/hooks/pre-commit and\n";
    cout << "post-commit around 'mygit commit'; colors only when stdout is a terminal.\n";
}

int main(int argc, char *argv[]) try
{
    if (argc < 2)
    {
        print_help();
        return 1;
    }

    string cmd = argv[1];
    MyGit git;
    bool ok = true;

    if (cmd == "help")
    {
        print_help();
    }
    else if (cmd == "version" || cmd == "--version")
    {
        cout << "mygit " << mygit::VERSION << endl;
    }
    else if (cmd == "verify-store" && argc == 2)
    {
        ok = git.verify_store();
    }
    else if (cmd == "init")
    {
        ok = git.init();
    }
    else if (cmd == "clone" && argc > 2)
    {
        ok = git.clone_repo(argv[2], argc > 3 ? argv[3] : "");
    }
    else if (cmd == "add")
    {
        if (argc > 2)
        {
            for (int i = 2; i < argc; ++i)
                ok = git.add(argv[i]) && ok;
        }
        else
        {
            cerr << "error: 'add' requires a file or directory;"
                 << " 'mygit add .' stages everything." << endl;
            ok = false;
        }
    }
    else if (cmd == "commit" && argc > 3 && string(argv[2]) == "-m")
    {
        ok = git.commit(argv[3]);
    }
    else if (cmd == "log")
    {
        // flags in any order, then at most one starting ref: 'mygit log
        // --oneline -n 3 feature' shows the three newest commits of feature
        bool oneline = false;
        long limit = 0;
        string start;
        bool bad = false;
        for (int i = 2; i < argc; ++i)
        {
            const string a = argv[i];
            if (a == "--oneline")
                oneline = true;
            else if (a == "-n" || a == "--max-count")
            {
                if (i + 1 >= argc)
                {
                    cerr << "fatal: '" << a << "' needs a number: 'mygit log -n <N>'." << endl;
                    bad = true;
                    break;
                }
                limit = atol(argv[++i]);
                if (limit <= 0)
                {
                    cerr << "fatal: '" << a << "' needs a positive number; got '" << argv[i] << "'." << endl;
                    bad = true;
                    break;
                }
            }
            else if (!start.empty())
            {
                cerr << "error: 'mygit log' walks one history at a time; "
                     << "pass at most one starting ref." << endl;
                bad = true;
                break;
            }
            else
                start = a;
        }
        ok = bad ? false : git.log(oneline, limit, start);
    }
    else if (cmd == "diff")
    {
        // --staged plus up to two refs: no ref keeps the plain modes, one
        // ref compares that snapshot to the worktree (or the index), two
        // refs compare the two snapshots directly
        bool staged = false;
        vector<string> refs;
        bool bad = false;
        for (int i = 2; i < argc; ++i)
        {
            const string a = argv[i];
            if (a == "--staged")
                staged = true;
            else if (refs.size() < 2)
                refs.push_back(a);
            else
            {
                cerr << "error: 'mygit diff' compares at most two refs; "
                     << "the rest are extra." << endl;
                bad = true;
                break;
            }
        }
        if (!bad && staged && refs.size() == 2)
        {
            cerr << "error: '--staged' already names its second snapshot; "
                 << "pass at most one ref with it." << endl;
            bad = true;
        }
        ok = bad ? false : git.diff(staged,
                                    refs.size() > 0 ? refs[0] : "",
                                    refs.size() > 1 ? refs[1] : "");
    }
    else if (cmd == "blame" && argc > 2)
    {
        ok = git.blame(argv[2], argc > 3 ? argv[3] : "");
    }
    else if (cmd == "show" && argc > 2)
    {
        ok = git.show(argv[2]);
    }
    else if (cmd == "checkout")
    {
        if (argc > 2 && string(argv[2]) == "-b")
        {
            if (argc > 3)
                ok = git.checkout_new_branch(argv[3]);
            else
            {
                cerr << "error: 'checkout -b' requires a branch name." << endl;
                ok = false;
            }
        }
        else if (argc > 2)
            ok = git.checkout(argv[2]);
        else
        {
            cerr << "error: 'checkout' requires a branch, a tag or a commit." << endl;
            ok = false;
        }
    }
    else if (cmd == "status")
    {
        ok = git.status();
    }
    else if (cmd == "branch")
    {
        if (argc > 2 && string(argv[2]) == "-d" && argc > 3)
            ok = git.delete_branch(argv[3], false);
        else if (argc > 2 && string(argv[2]) == "-D" && argc > 3)
            ok = git.delete_branch(argv[3], true);
        else if (argc > 2)
            ok = git.create_branch(argv[2]);
        else
            ok = git.list_branches();
    }
    else if (cmd == "merge" && argc > 2)
    {
        ok = git.merge(argv[2]);
    }
    else if (cmd == "revert")
    {
        // forms: revert <rev> | revert -m 1|2 <rev>
        int mainline = 0;
        string target;
        bool bad = false;
        if (argc > 2 && string(argv[2]) == "-m")
        {
            if (argc > 4 && (string(argv[3]) == "1" || string(argv[3]) == "2"))
            {
                mainline = argv[3][0] - '0';
                target = argv[4];
            }
            else
                bad = true;
        }
        else if (argc > 2)
            target = argv[2];
        else
            bad = true;

        if (bad)
        {
            cerr << "error: usage 'mygit revert <commit|tag|branch>'; "
                 << "pass -m 1 or -m 2 to pick a merge commit's line." << endl;
            ok = false;
        }
        else
            ok = git.revert(target, mainline);
    }
    else if (cmd == "cherry-pick")
    {
        // forms: cherry-pick <rev> | cherry-pick -m 1|2 <rev> | --abort
        if (argc > 2 && string(argv[2]) == "--abort")
        {
            ok = git.cherry_pick_abort();
        }
        else
        {
            int mainline = 0;
            string target;
            bool bad = false;
            if (argc > 2 && string(argv[2]) == "-m")
            {
                if (argc > 4 && (string(argv[3]) == "1" || string(argv[3]) == "2"))
                {
                    mainline = argv[3][0] - '0';
                    target = argv[4];
                }
                else
                    bad = true;
            }
            else if (argc > 2)
                target = argv[2];
            else
                bad = true;

            if (bad)
            {
                cerr << "error: usage 'mygit cherry-pick <commit|tag>'; "
                     << "pass -m 1 or -m 2 to pick a merge commit's line, "
                     << "or --abort to back out of a conflicted pick." << endl;
                ok = false;
            }
            else
                ok = git.cherry_pick(target, mainline);
        }
    }
    else if (cmd == "grep")
    {
        if (argc > 2)
            ok = git.grep(argv[2], argc > 3 ? argv[3] : "");
        else
        {
            cerr << "error: 'grep' needs a pattern; "
                 << "usage 'mygit grep <pattern> [path-prefix]'." << endl;
            ok = false;
        }
    }
    else if (cmd == "tag")
    {
        if (argc > 3 && string(argv[2]) == "-d")
            ok = git.delete_tag(argv[3]);
        else if (argc > 2 && string(argv[2]) == "-d")
        {
            cerr << "error: 'tag -d' requires a tag name." << endl;
            ok = false;
        }
        else if (argc > 2)
            ok = git.create_tag(argv[2], argc > 3 ? argv[3] : "");
        else
            ok = git.list_tags();
    }
    else if (cmd == "remote")
    {
        if (argc > 4 && string(argv[2]) == "add")
            ok = git.remote_add(argv[3], argv[4]);
        else if (argc > 2 && string(argv[2]) == "add")
        {
            cerr << "error: 'remote add' needs a name and a path: "
                 << "mygit remote add <name> <path>." << endl;
            ok = false;
        }
        else if (argc > 3 && string(argv[2]) == "remove")
            ok = git.remote_remove(argv[3]);
        else if (argc > 2 && string(argv[2]) == "remove")
        {
            cerr << "error: 'remote remove' requires a name." << endl;
            ok = false;
        }
        else if (argc == 2)
            ok = git.remote_list(false);
        else if (argc == 3 && string(argv[2]) == "-v")
            ok = git.remote_list(true);
        else
        {
            cerr << "error: unknown remote subcommand; "
                 << "use add, remove, -v or nothing." << endl;
            ok = false;
        }
    }
    else if (cmd == "push")
    {
        // forms: push <remote> | push <remote> <branch|tag> ; --force
        // lands anywhere in the argument list, like git
        string remote, name;
        bool force = false;
        for (int i = 2; i < argc; ++i)
        {
            if (string(argv[i]) == "--force" || string(argv[i]) == "-f")
                force = true;
            else if (remote.empty())
                remote = argv[i];
            else if (name.empty())
                name = argv[i];
        }
        if (remote.empty())
        {
            cerr << "error: usage 'mygit push <remote> [branch|tag]'; "
                 << "--force overwrites a ref that would not fast-forward."
                 << endl;
            ok = false;
        }
        else
            ok = git.push(remote, name, force);
    }
    else if (cmd == "fetch")
    {
        // no argument fetches every configured remote
        ok = git.fetch(argc > 2 ? argv[2] : "");
    }
    else if (cmd == "pull")
    {
        if (argc > 2)
            ok = git.pull(argv[2], argc > 3 ? argv[3] : "");
        else
        {
            cerr << "error: usage 'mygit pull <remote> [branch]'." << endl;
            ok = false;
        }
    }
    else if (cmd == "cat-file" && argc > 2)
    {
        ok = git.cat_file(argv[2]);
    }
    else if (cmd == "restore")
    {
        if (argc > 3 && string(argv[2]) == "--staged")
        {
            for (int i = 3; i < argc; ++i)
                ok = git.unstage(argv[i]) && ok;
        }
        else if (argc > 2 && string(argv[2]) == "--staged")
        {
            cerr << "error: 'restore --staged' requires at least one file." << endl;
            ok = false;
        }
        else if (argc > 2)
        {
            for (int i = 2; i < argc; ++i)
                ok = git.restore(argv[i]) && ok;
        }
        else
        {
            cerr << "error: 'restore' requires a file; '--staged' unstages instead." << endl;
            ok = false;
        }
    }
    else if (cmd == "rm" && argc > 2)
    {
        if (argc > 3 && string(argv[2]) == "--cached")
            for (int i = 3; i < argc; ++i)
                ok = git.remove_staged(argv[i]) && ok;
        else
            for (int i = 2; i < argc; ++i)
                ok = git.remove_file(argv[i]) && ok;
    }
    else if (cmd == "stash")
    {
        if (argc == 2)
            ok = git.stash();
        else if (string(argv[2]) == "list")
            ok = git.stash_list();
        else if (string(argv[2]) == "pop")
            ok = git.stash_pop(true);
        else if (string(argv[2]) == "apply")
            ok = git.stash_pop(false);
        else if (string(argv[2]) == "drop")
            ok = git.stash_drop();
        else
        {
            cerr << "error: unknown stash subcommand; try 'mygit help'." << endl;
            ok = false;
        }
    }
    else
    {
        cerr << "Unknown command or missing arguments. Try 'mygit help'." << endl;
        return 1;
    }

    return ok ? 0 : 1;
}
catch (const std::exception& error)
{
    cerr << "fatal: " << error.what() << endl;
    return 1;
}
