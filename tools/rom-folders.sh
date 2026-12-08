#!/bin/sh
# rom-folders.sh — move loose ROMs under roms/<System>/ into one folder per
# game, following the style of roms/SNES/FinalFight3 (CamelCase, no spaces
# or punctuation).
#
# One script for every system directory. Grouping uses NSO's src/version.h
# normalizer and that system's patch-tag table, so folders match how NSO
# already groups versions of the same game. Same-stem .ips/.bps/.ups patches
# travel with their ROM. Existing folders are reused when a key already
# lives there. BIOS / save / config files are left alone.
#
# Usage (from the NSO root, or via an absolute path to this script):
#   tools/rom-folders.sh              dry-run every roms/<System>/ directory
#   tools/rom-folders.sh roms/SNES    dry-run one system (path or name)
#   tools/rom-folders.sh --apply ...  actually move (never overwrites)
#
# Default is a dry run that prints mkdir/mv plans. Nothing is moved, deleted,
# or modified unless --apply is given. On a name collision the file is skipped
# and reported. File contents are never changed.
set -eu

usage() {
    sed -n '2,20p' "$0" | sed 's/^# \{0,1\}//'
}

apply=0
DIR_ARG=""
while [ $# -gt 0 ]; do
    case $1 in
        --apply) apply=1 ;;
        -h|--help) usage; exit 0 ;;
        --) shift; break ;;
        -*)
            printf '%s\n' "unknown option: $1" >&2
            usage >&2
            exit 2
            ;;
        *)
            if [ -n "$DIR_ARG" ]; then
                printf '%s\n' "unexpected argument: $1" >&2
                exit 2
            fi
            DIR_ARG=$1
            ;;
    esac
    shift
done

SCRIPT_DIR=$(CDPATH= cd -P -- "$(dirname -- "$0")" && pwd)
if [ -f "$SCRIPT_DIR/../src/version.h" ]; then
    ROOT=$(CDPATH= cd -P -- "$SCRIPT_DIR/.." && pwd)
elif [ -f "$SCRIPT_DIR/src/version.h" ]; then
    ROOT=$SCRIPT_DIR
else
    printf '%s\n' "cannot find NSO src/version.h relative to $0" >&2
    exit 1
fi

resolve_sys_dir() {
    _d=$1
    if [ -d "$_d" ]; then
        CDPATH= cd -P -- "$_d" && pwd
        return
    fi
    if [ -d "$ROOT/$_d" ]; then
        CDPATH= cd -P -- "$ROOT/$_d" && pwd
        return
    fi
    if [ -d "$ROOT/roms/$_d" ]; then
        CDPATH= cd -P -- "$ROOT/roms/$_d" && pwd
        return
    fi
    printf '%s\n' "not a system ROM directory: $1" >&2
    return 1
}

sys_id_of() {
    _base=$(basename "$1")
    case $_base in
        SNES|snes) printf '%s\n' snes ;;
        NES|nes) printf '%s\n' nes ;;
        MegaDrive|megadrive|Genesis|MD) printf '%s\n' megadrive ;;
        N64|n64) printf '%s\n' n64 ;;
        GameCube|gamecube|GC) printf '%s\n' gamecube ;;
        Dreamcast|dreamcast|DC) printf '%s\n' dreamcast ;;
        NEOGEO|neogeo|NeoGeo) printf '%s\n' neogeo ;;
        PSX|psx|PS1) printf '%s\n' psx ;;
        *) printf '%s\n' "$_base" | tr '[:upper:]' '[:lower:]' ;;
    esac
}

relpath() {
    _p=$1
    case $_p in
        "$ROOT"/*) printf '%s\n' "${_p#"$ROOT"/}" ;;
        *) printf '%s\n' "$_p" ;;
    esac
}

# Shell-quote a string for a printable plan line.
sq() {
    printf "'%s'" "$(printf '%s' "$1" | sed "s/'/'\\\\''/g")"
}

KEYC=$SCRIPT_DIR/rom-folders-key.c
if [ ! -f "$KEYC" ]; then
    printf '%s\n' "missing $KEYC" >&2
    exit 1
fi

WORK=${TMPDIR:-/tmp}/nso-rom-folders.$$
mkdir -p "$WORK"
HELPER=$WORK/key
cleanup() { rm -rf "$WORK"; }
trap cleanup EXIT INT TERM HUP

if ! cc -std=c23 -O2 -I"$ROOT/src" -o "$HELPER" "$KEYC"; then
    printf '%s\n' "failed to compile $KEYC (need a C compiler and src/version.h)" >&2
    exit 1
fi

# Write a human plan for one system dir to stdout; machine plan (mkdir/mv/skip
# records) to $1 (the system abs path is $2).
plan_system() {
    machine=$1
    abs=$2
    sys=$(sys_id_of "$abs")
    rel=$(relpath "$abs")
    swork=$WORK/sys
    rm -rf "$swork"
    mkdir -p "$swork"
    : >"$machine"
    : >"$swork/exist"

    find "$abs" -mindepth 1 -maxdepth 1 -type f ! -name '.*' -print | LC_ALL=C sort >"$swork/files" || true

    if [ -s "$swork/files" ]; then
        while IFS= read -r f || [ -n "$f" ]; do
            basename "$f"
        done <"$swork/files" | "$HELPER" "$sys" >"$swork/meta"
        paste -d '	' "$swork/files" "$swork/meta" >"$swork/joined"
    else
        : >"$swork/joined"
    fi

    find "$abs" -mindepth 1 -maxdepth 1 -type d ! -name '.*' -print | LC_ALL=C sort >"$swork/dirs" || true
    if [ -s "$swork/dirs" ]; then
        while IFS= read -r d || [ -n "$d" ]; do
            dname=$(basename "$d")
            find "$d" -mindepth 1 -maxdepth 1 -type f ! -name '.*' -print | LC_ALL=C sort >"$swork/inside" || true
            if [ -s "$swork/inside" ]; then
                while IFS= read -r f || [ -n "$f" ]; do
                    basename "$f"
                done <"$swork/inside" | "$HELPER" "$sys" | awk -F '	' -v dname="$dname" '
                    $2 == "rom" || $2 == "patch" {
                        if ($4 != "") printf "%s\t%s\n", $4, dname
                    }'
            fi
        done <"$swork/dirs" >"$swork/exist"
    fi

    awk -F '	' -v existf="$swork/exist" -v abs="$abs" -v root="$ROOT" -v outm="$machine" '
    function q(s,    t) {
        t = s
        gsub(/\047/, "\047\\\047\047", t)
        return "\047" t "\047"
    }
    function relp(p,    pref) {
        pref = root "/"
        if (root != "" && index(p, pref) == 1) return substr(p, length(pref) + 1)
        return p
    }
    BEGIN {
        while ((getline line < existf) > 0) {
            split(line, a, "\t")
            k = a[1]; f = a[2]
            if (k == "" || f == "") continue
            if (exist[k] == "") exist[k] = f
            if (exist2[k] == "" && f != exist[k]) exist2[k] = f
        }
        close(existf)
    }
    {
        path = $1; name = $2; kind = $3; base = $4; key = $5; folder = $6
        if (NF < 6) next
        if (kind != "rom" && kind != "patch") {
            printf("# leave %s (not a game ROM or patch)\n", q(relp(path)))
            left++
            next
        }
        n++
        paths[n] = path
        names[n] = name
        kinds[n] = kind
        bases[n] = base
        keys[n] = key
        folders[n] = folder
        stem = name
        sub(/\.[^.]*$/, "", stem)
        stems[n] = stem
        if (kind == "rom" && key != "") {
            if (romcount[key] == 0) firstbase[key] = base
            romcount[key]++
            if (wantfold[key] == "") wantfold[key] = folder
        }
        if (kind == "patch") patchn[++np] = n
    }
    END {
        for (i = 1; i <= np; i++) {
            pi = patchn[i]
            st = stems[pi]
            for (j = 1; j <= n; j++) {
                if (kinds[j] == "rom" && stems[j] == st) {
                    keys[pi] = keys[j]
                    folders[pi] = folders[j]
                    bases[pi] = bases[j]
                    break
                }
            }
            k = keys[pi]
            if (k != "") {
                if (romcount[k] == 0) firstbase[k] = bases[pi]
                romcount[k]++
                if (wantfold[k] == "") wantfold[k] = folders[pi]
            }
        }

        moves = 0; mkdirs = 0; reuse = 0; skips = 0; ambig = 0; groups = 0; /* left is counted while scanning */
        merges = 0

        for (k in romcount) {
            dest = ""
            reused = 0
            if (exist[k] != "") {
                dest = exist[k]
                reused = 1
                if (exist2[k] != "") {
                    printf("# ambiguous: key %s already in folders %s and %s; reusing %s\n",
                           q(k), q(exist[k]), q(exist2[k]), q(dest))
                    ambig++
                }
            } else {
                dest = wantfold[k]
                if (dest == "") dest = "Unknown"
                if (claim[dest] != "" && claim[dest] != k) {
                    printf("# ambiguous: folder %s wanted by both \"%s\" and \"%s\" — skipping the latter\n",
                           q(dest), firstbase[claim[dest]], firstbase[k])
                    skipkey[k] = 1
                    ambig++
                    continue
                }
            }
            claim[dest] = k
            destf[k] = dest
            if (reused) reuse++
            groups++
            if (romcount[k] > 1) {
                merges++
                if (reused)
                    printf("# merge: %d files of \"%s\" reuse folder %s\n", romcount[k], firstbase[k], q(dest))
                else
                    printf("# merge: %d files of \"%s\" -> %s\n", romcount[k], firstbase[k], q(dest))
            }
        }

        for (k in destf) {
            if (skipkey[k]) continue
            dest = destf[k]
            destpath = abs "/" dest
            isnew = (system("test -d " q(destpath)) != 0)
            if (isnew && !mkdone[dest]++) {
                printf("mkdir -p %s\n", q(relp(destpath)))
                printf("mkdir\t%s\n", destpath) >> outm
                mkdirs++
            }
        }

        for (i = 1; i <= n; i++) {
            k = keys[i]
            if (k == "" || skipkey[k] || destf[k] == "") {
                if (kinds[i] == "rom" || kinds[i] == "patch") {
                    printf("# skip %s (no folder)\n", q(relp(paths[i])))
                    printf("skip\t%s\tno-folder\n", paths[i]) >> outm
                    skips++
                }
                continue
            }
            dest = destf[k]
            src = paths[i]
            dst = abs "/" dest "/" names[i]
            if (system("test -e " q(dst)) == 0) {
                printf("# skip (would overwrite) %s -> %s\n", q(relp(src)), q(relp(dst)))
                printf("skip\t%s\t%s\n", src, dst) >> outm
                skips++
                continue
            }
            printf("mv %s %s\n", q(relp(src)), q(relp(dst)))
            printf("mv\t%s\t%s\n", src, dst) >> outm
            moves++
        }

        printf("# %s: %d move%s, %d new folder%s, %d reused, %d skipped, %d left loose, %d group%s, %d merge%s, %d ambiguous\n",
               relp(abs),
               moves, (moves == 1) ? "" : "s",
               mkdirs, (mkdirs == 1) ? "" : "s",
               reuse, skips, left,
               groups, (groups == 1) ? "" : "s",
               merges, (merges == 1) ? "" : "s",
               ambig)
        printf("summary\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\n",
               moves, mkdirs, reuse, skips, groups, merges, ambig, left) >> outm
    }
    ' "$swork/joined"
}

apply_machine_plan() {
    # Read mkdir/mv/skip/summary records. Never overwrite an existing dest.
    # Never delete. Keep going after a single-file error.
    mfile=$1
    [ -f "$mfile" ] || return 0
    applied=0
    failed=0
    skipped=0
    tab=$(printf '\t')
    while IFS= read -r line || [ -n "$line" ]; do
        [ -n "$line" ] || continue
        op=${line%%"$tab"*}
        rest=${line#"$op"}
        rest=${rest#"$tab"}
        a=${rest%%"$tab"*}
        b=${rest#"$a"}
        b=${b#"$tab"}
        case $op in
            mkdir)
                if [ -d "$a" ]; then
                    continue
                fi
                if mkdir -p "$a"; then
                    :
                else
                    printf '%s\n' "mkdir failed: $a" >&2
                    failed=$((failed + 1))
                fi
                ;;
            mv)
                if [ ! -e "$a" ]; then
                    printf '%s\n' "missing source: $a" >&2
                    failed=$((failed + 1))
                    continue
                fi
                if [ -e "$b" ]; then
                    printf '%s\n' "skip (would overwrite): $a -> $b" >&2
                    skipped=$((skipped + 1))
                    continue
                fi
                if [ ! -d "$(dirname "$b")" ]; then
                    if ! mkdir -p "$(dirname "$b")"; then
                        printf '%s\n' "mkdir failed: $(dirname "$b")" >&2
                        failed=$((failed + 1))
                        continue
                    fi
                fi
                if mv "$a" "$b"; then
                    applied=$((applied + 1))
                else
                    printf '%s\n' "mv failed: $a -> $b" >&2
                    failed=$((failed + 1))
                fi
                ;;
            skip) skipped=$((skipped + 1)) ;;
            summary) ;;
            *) ;;
        esac
    done <"$mfile"
    printf '# applied %d, skipped %d, failed %d\n' "$applied" "$skipped" "$failed"
}

SYS_LIST=$WORK/systems
: >"$SYS_LIST"
if [ -n "$DIR_ARG" ]; then
    resolve_sys_dir "$DIR_ARG" >>"$SYS_LIST"
else
    if [ ! -d "$ROOT/roms" ]; then
        printf '%s\n' "no $ROOT/roms" >&2
        exit 1
    fi
    find "$ROOT/roms" -mindepth 1 -maxdepth 1 -type d ! -name '.*' -print | LC_ALL=C sort >"$SYS_LIST"
fi

if [ "$apply" -eq 0 ]; then
    printf '%s\n' "# dry-run (no changes). Pass --apply to move."
else
    printf '%s\n' "# --apply: moving files (no overwrites, no deletes)."
fi

n=0
while IFS= read -r sysdir || [ -n "$sysdir" ]; do
    [ -n "$sysdir" ] || continue
    n=$((n + 1))
    machine=$WORK/plan.$n
    printf '%s\n' "#"
    printf '%s\n' "# === $(relpath "$sysdir")  (sys=$(sys_id_of "$sysdir")) ==="
    plan_system "$machine" "$sysdir"
    if [ "$apply" -eq 1 ]; then
        apply_machine_plan "$machine"
    fi
done <"$SYS_LIST"
