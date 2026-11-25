# bash completion for mygit
# source this file or drop it into ~/.local/share/bash-completion/completions/mygit

_mygit()
{
    local cur="${COMP_WORDS[COMP_CWORD]}"
    local prev="${COMP_WORDS[COMP_CWORD-1]}"
    local cmds="init add commit log diff show checkout status rm help version"

    case "$prev" in
        commit) COMPREPLY=($(compgen -W "-m" -- "$cur")); return ;;
        log)    COMPREPLY=($(compgen -W "--oneline" -- "$cur")); return ;;
        diff)   COMPREPLY=($(compgen -W "--staged" -- "$cur")); return ;;
        rm)     COMPREPLY=($(compgen -W "--cached" -- "$cur")); return ;;
    esac

    COMPREPLY=($(compgen -W "$cmds" -- "$cur"))
}
complete -F _mygit mygit
