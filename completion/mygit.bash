# bash completion for mygit
# source this file or drop it into ~/.local/share/bash-completion/completions/mygit

_mygit()
{
    local cur="${COMP_WORDS[COMP_CWORD]}"
    local prev="${COMP_WORDS[COMP_CWORD-1]}"
    local cmds="init clone stash verify-store add commit log diff blame grep show status branch checkout merge revert cherry-pick tag remote push fetch pull cat-file restore rm help version"

    # refs read straight from the store, so completion works in any repo
    local branches="" tags="" remotes="" tracking=""
    if [[ -d .mygit/refs/heads ]]; then
        branches=$(ls .mygit/refs/heads 2>/dev/null)
    fi
    if [[ -d .mygit/tags ]]; then
        tags=$(ls .mygit/tags 2>/dev/null)
    fi
    if [[ -f .mygit/remotes ]]; then
        # the remote table is "name<TAB>path" per line: name is column one
        remotes=$(cut -f1 .mygit/remotes 2>/dev/null)
    fi
    if [[ -d .mygit/refs/remotes ]]; then
        # tracking refs complete as <remote>/<branch> pairs, the form
        # merge, checkout and the other revision commands resolve
        local d b r
        for d in .mygit/refs/remotes/*; do
            [[ -d "$d" ]] || continue
            r="${d##*/}"
            for b in "$d"/*; do
                [[ -f "$b" ]] || continue
                tracking="$tracking $r/${b##*/}"
            done
        done
        tracking="${tracking# }"
    fi

    case "$prev" in
        commit) COMPREPLY=($(compgen -W "-m" -- "$cur")); return ;;
        log)
            if [[ "$cur" == -* ]]; then
                COMPREPLY=($(compgen -W "--oneline -n --max-count" -- "$cur"))
            else
                # log <ref>: walk from any branch, tag or tracking ref
                COMPREPLY=($(compgen -W "$branches $tags $tracking" -- "$cur"))
            fi
            return ;;
        -n)
            # the count after 'log -n' is a number: nothing to complete
            COMPREPLY=(); return ;;
        diff)
            if [[ "$cur" == -* ]]; then
                COMPREPLY=($(compgen -W "--staged" -- "$cur"))
            else
                # one or two refs, every revision form diff resolves
                COMPREPLY=($(compgen -W "$branches $tags $tracking" -- "$cur"))
            fi
            return ;;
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
                COMPREPLY=($(compgen -W "-b $branches $tags $tracking" -- "$cur"))
            fi
            return ;;
        merge)
            COMPREPLY=($(compgen -W "--abort $branches $tags $tracking" -- "$cur")); return ;;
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
        remote)
            COMPREPLY=($(compgen -W "add remove -v $remotes" -- "$cur")); return ;;
        push)
            if [[ "${COMP_WORDS[COMP_CWORD-2]}" == "push" ]]; then
                COMPREPLY=($(compgen -W "--force -f $remotes" -- "$cur"))
            else
                COMPREPLY=($(compgen -W "$branches $tags" -- "$cur"))
            fi
            return ;;
        fetch)
            COMPREPLY=($(compgen -W "$remotes" -- "$cur")); return ;;
        pull)
            COMPREPLY=($(compgen -W "$remotes" -- "$cur")); return ;;
    esac

    COMPREPLY=($(compgen -W "$cmds" -- "$cur"))
}
complete -F _mygit mygit
