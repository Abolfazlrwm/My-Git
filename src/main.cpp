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
    cout << "  add <file>...         stage one or more files\n";
    cout << "  commit -m <message>   snapshot the staging area\n";
    cout << "  log [--oneline]       show commit history, newest first\n";
    cout << "  diff [--staged]       line diff: tree vs index, or index vs HEAD\n";
    cout << "  show <hash|tag>       inspect a single commit\n";
    cout << "  status                show staged, unstaged and untracked changes\n";
    cout << "  branch [name]         list branches, or create one\n";
    cout << "  checkout <name|hash>  switch to a branch/tag, or detach at a commit\n";
    cout << "  merge <branch>        fast-forward the current branch to another\n";
    cout << "  tag [name [hash]]     list tags, or tag a commit\n";
    cout << "  restore <file>        discard unstaged edits, back to HEAD's content\n";
    cout << "  rm [--cached] <file>  remove a file, staging the deletion\n";
    cout << "  help                  show this message\n";
    cout << "  version               print the version\n\n";
    cout << "Respects .mygitignore; colors only when stdout is a terminal.\n";
}

int main(int argc, char *argv[])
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
    else if (cmd == "init")
    {
        git.init();
    }
    else if (cmd == "add" && argc > 2)
    {
        for (int i = 2; i < argc; ++i)
            git.add(argv[i]);
    }
    else if (cmd == "commit" && argc > 3 && string(argv[2]) == "-m")
    {
        git.commit(argv[3]);
    }
    else if (cmd == "log")
    {
        git.log(argc > 2 && string(argv[2]) == "--oneline");
    }
    else if (cmd == "diff")
    {
        git.diff(argc > 2 && string(argv[2]) == "--staged");
    }
    else if (cmd == "show" && argc > 2)
    {
        git.show(argv[2]);
    }
    else if (cmd == "checkout" && argc > 2)
    {
        git.checkout(argv[2]);
    }
    else if (cmd == "status")
    {
        git.status();
    }
    else if (cmd == "branch")
    {
        if (argc > 2 && string(argv[2]) == "-d" && argc > 3)
            ok = git.delete_branch(argv[3], false);
        else if (argc > 2 && string(argv[2]) == "-D" && argc > 3)
            ok = git.delete_branch(argv[3], true);
        else if (argc > 2)
            git.create_branch(argv[2]);
        else
            git.list_branches();
    }
    else if (cmd == "merge" && argc > 2)
    {
        ok = git.merge(argv[2]);
    }
    else if (cmd == "tag")
    {
        if (argc > 2)
            git.create_tag(argv[2], argc > 3 ? argv[3] : "");
        else
            git.list_tags();
    }
    else if (cmd == "restore" && argc > 2)
    {
        for (int i = 2; i < argc; ++i)
            git.restore(argv[i]);
    }
    else if (cmd == "rm" && argc > 2)
    {
        if (argc > 3 && string(argv[2]) == "--cached")
            for (int i = 3; i < argc; ++i)
                git.remove_staged(argv[i]);
        else
            for (int i = 2; i < argc; ++i)
                git.remove_file(argv[i]);
    }
    else
    {
        cerr << "Unknown command or missing arguments. Try 'mygit help'." << endl;
        return 1;
    }

    return ok ? 0 : 1;
}
