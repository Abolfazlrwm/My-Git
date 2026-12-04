# bash completion for mygit
# source this file or drop it into ~/.local/share/bash-completion/completions/mygit

_mygit()
{
    local cur="${COMP_WORDS[COMP_CWORD]}"
    local prev="${COMP_WORDS[COMP_CWORD-1]}"
    local cmds="init add commit log diff blame grep show status branch checkout merge revert cherry-pick tag cat-file restore rm help version"

    # refs read straight from the store, so completion works in any repo
    local branches="" tags=""
    if [[ -d .mygit/refs/heads ]]; then
        branches=$(ls .mygit/refs/heads 2>/dev/null)
    fi
    if [[ -d .mygit/tags ]]; then
        tags=$(ls .mygit/tags 2>/dev/null)
    fi

    case "$prev" in
        commit) COMPREPLY=($(compgen -W "-m" -- "$cur")); return ;;
        log)    COMPREPLY=($(compgen -W "--oneline" -- "$cur")); return ;;
        diff)   COMPREPLY=($(compgen -W "--staged" -- "$cur")); return ;;
        add)    COMPREPLY=($(compgen -W "-A --all" -- "$cur")); return ;;
        restore) COMPREPLY=($(compgen -W "--staged" -- "$cur")); return ;;
        rm)     COMPREPLY=($(compgen -W "--cached" -- "$cur")); return ;;
        branch) COMPREPLY=($(compgen -W "-d -D" -- "$cur")); return ;;
        tag)    COMPREPLY=($(compgen -W "-d" -- "$cur")); return ;;
        checkout)
            if [[ "${COMP_WORDS[COMP_CWORD-2]}" == "-b" ]]; then
                # mygit checkout -b <new name>: complete existing branches
                COMPREPLY=($(compgen -W "$branches" -- "$cur"))
            else
                COMPREPLY=($(compgen -W "-b $branches $tags" -- "$cur"))
            fi
            return ;;
        merge)
            COMPREPLY=($(compgen -W "--abort $branches" -- "$cur")); return ;;
        revert)
            if [[ "${COMP_WORDS[COMP_CWORD-2]}" == "-m" ]]; then
                COMPREPLY=($(compgen -W "1 2" -- "$cur"))
            else
                COMPREPLY=($(compgen -W "-m $tags $branches" -- "$cur"))
            fi
            return ;;
        cherry-pick)
            if [[ "${COMP_WORDS[COMP_CWORD-2]}" == "-m" ]]; then
                COMPREPLY=($(compgen -W "1 2" -- "$cur"))
            else
                COMPREPLY=($(compgen -W "--abort -m $tags $branches" -- "$cur"))
            fi
            return ;;
    esac

    COMPREPLY=($(compgen -W "$cmds" -- "$cur"))
}
complete -F _mygit mygit
