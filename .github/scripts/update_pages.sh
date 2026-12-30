#!/usr/bin/env bash
# Updates the live demos on the gh-pages branch, changing only the folders named, so that
# publishing one demo (e.g. master's, at the root) never removes another (a branch's or a PR's).
#
#   update_pages.sh publish <source dir> <folder>...   Replace each folder with the source dir's files.
#                                                       "." is the root: there only the files that
#                                                       are in the source dir are replaced, since the
#                                                       other demos live in its subfolders.
#   update_pages.sh delete <folder>...                 Remove each folder.
#
# Environment: PAGES_REMOTE (the repository URL, with credentials), PAGES_MESSAGE (commit message).
# Other deploys may update gh-pages at the same time, so a rejected push is retried on top of theirs.
set -euo pipefail

mode="$1"
shift
if [ "$mode" = publish ]; then
    source_dir="$(cd "$1" && pwd)"
    shift
fi
[ "$#" -gt 0 ] || { echo "No folders given" >&2; exit 1; }
for folder in "$@"; do
    case "$folder" in
        /* | *..* | "") echo "Bad folder: '$folder'" >&2; exit 1 ;;
    esac
done

work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
git init -q "$work"
cd "$work"
git config user.name "github-actions[bot]"
git config user.email "41898282+github-actions[bot]@users.noreply.github.com"
git remote add origin "$PAGES_REMOTE"

for attempt in 1 2 3 4 5; do
    if git fetch -q --depth 1 origin gh-pages 2>/dev/null; then
        git checkout -q -B gh-pages FETCH_HEAD
    else
        # No gh-pages branch yet
        git checkout -q --orphan gh-pages
        git rm -rfq --ignore-unmatch .
    fi
    git clean -fdxq

    for folder in "$@"; do
        if [ "$mode" = delete ]; then
            [ "$folder" != . ] || { echo "Refusing to delete the whole site" >&2; exit 1; }
            rm -rf "$folder"
        elif [ "$folder" = . ]; then
            cp -R "$source_dir"/. .
        else
            rm -rf "$folder"
            mkdir -p "$folder"
            cp -R "$source_dir"/. "$folder"/
        fi
    done
    touch .nojekyll # Serve files as they are

    git add -A
    if git diff --cached --quiet; then
        echo "gh-pages is already up to date"
        exit 0
    fi
    git commit -qm "$PAGES_MESSAGE"
    if git push -q origin gh-pages; then
        echo "Updated gh-pages: $*"
        exit 0
    fi
    echo "gh-pages changed while updating it; retrying (attempt $attempt)" >&2
    sleep $((attempt * 3 + RANDOM % 5))
done
echo "Gave up updating gh-pages" >&2
exit 1
