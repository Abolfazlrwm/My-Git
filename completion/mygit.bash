# bash completion for mygit
# source this file or drop it into ~/.local/share/bash-completion/completions/mygit

_mygit()
{
    local cur="${COMP_WORDS[COMP_CWORD]}"
    local prev="${COMP_WORDS[COMP_CWORD-1]}"
    local cmds="init add commit log diff show status branch checkout merge tag restore rm help version"

    case "$prev" in
        commit) COMPREPLY=($(compgen -W "-m" -- "$cur")); return ;;
        log)    COMPREPLY=($(compgen -W "--oneline" -- "$cur")); return ;;
        diff)   COMPREPLY=($(compgen -W "--staged" -- "$cur")); return ;;
        rm)     COMPREPLY=($(compgen -W "--cached" -- "$cur")); return ;;
        branch) COMPREPLY=($(compgen -W "-d -D" -- "$cur")); return ;;
        merge|checkout)
            # complete with local branch names straight from the refs dir
            local refs=""
            if [[ -d .mygit/refs/heads ]]; then
                refs=$(ls .mygit/refs/heads 2>/dev/null)
            fi
            COMPREPLY=($(compgen -W "$refs" -- "$cur")); return ;;
    esac

    COMPREPLY=($(compgen -W "$cmds" -- "$cur"))
}
complete -F _mygit mygit
