#include "MyGit.hpp"
#include <iostream>
#include <string>

using namespace std;

void print_help()
{
    cout << "MyGit v1.1.0 - a tiny version control system\n\n";
    cout << "Usage: mygit <command> [<args>]\n\n";
    cout << "Commands:\n";
    cout << "  init                  create an empty repository (.mygit/)\n";
    cout << "  add <file>...         stage one or more files\n";
    cout << "  commit -m <message>   snapshot the staging area\n";
    cout << "  log [--oneline]       show commit history, newest first\n";
    cout << "  diff [--staged]       line diff: tree vs index, or index vs HEAD\n";
    cout << "  checkout <hash>       restore the tree of a past commit\n";
    cout << "  status                show staged and unstaged changes\n";
    cout << "  help                  show this message\n";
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

    if (cmd == "help")
    {
        print_help();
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
    else if (cmd == "checkout" && argc > 2)
    {
        git.checkout(argv[2]);
    }
    else if (cmd == "status")
    {
        git.status();
    }
    else if (cmd == "diff")
    {
        git.diff(argc > 2 && string(argv[2]) == "--staged");
    }
    else
    {
        cerr << "Unknown command or missing arguments. Try 'mygit help'." << endl;
        return 1;
    }

    return 0;
}
