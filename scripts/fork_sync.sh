#!/usr/bin/env bash
# Merges upstream into the checked-out fork branch: the nightly fork-sync workflow, or by hand.
#
#   git remote add upstream https://github.com/bve/OpenOSC.git && git fetch upstream main
#   scripts/fork_sync.sh [ref, default upstream/main]
#
# Exit 0: merged and committed.  3: already up to date.
#      2: conflicts this script cannot settle, listed in conflicts.txt; the branch is as it was.
#      4: the merge went through but the translations could not be put right; the branch is as it was.
#      5: nothing was tried: the work tree has changes of its own, or git could not start the merge.
#
# The fork changes a few files upstream keeps changing: the locales (three strings of its own and
# Danish), the generated translation tables and fonts, and three tests that list the languages. A
# conflict there is settled by taking upstream's file and letting scripts/fork_locale.py and the
# generators add the fork's part again. The workflow files stay as the fork has them: GitHub's own
# token may not push changes to them, and upstream's run for bve/OpenOSC only.
set -uo pipefail
ref="${1:-upstream/main}"
cd "$(git rev-parse --show-toplevel)"

if git merge-base --is-ancestor "$ref" HEAD; then exit 3; fi
if ! git diff --quiet || ! git diff --cached --quiet; then echo "Commit or stash your changes first." >&2; exit 5; fi
before=$(git rev-parse HEAD)
rm -f conflicts.txt

remade() { # Files the fork makes again from upstream's version.
    case "$1" in
        locales/da.json) return 1 ;;
        locales/*.json | test/test_i18n/test_i18n.cpp | scripts/tests/test_i18n_tool.py | scripts/tests/test_font_pack.py) return 0 ;;
        include/openosc/i18n/text_id.hpp | src/i18n/catalog.cpp | src/ui/fonts/*.c) return 0 ;;
    esac
    return 1
}

git merge --no-commit --no-ff "$ref" >/dev/null 2>&1
if ! git rev-parse -q --verify MERGE_HEAD >/dev/null; then echo "git could not start the merge of $ref." >&2; exit 5; fi
unsettled=()
while IFS= read -r file; do
    [ -n "$file" ] || continue
    case "$file" in .github/workflows/*) continue ;; esac
    if remade "$file" && git checkout --theirs -- "$file" 2>/dev/null; then git add -- "$file"
    else unsettled+=("$file"); fi
done < <(git diff --name-only --diff-filter=U)
if [ ${#unsettled[@]} -gt 0 ]; then
    git reset -q --hard "$before"
    printf '%s\n' "${unsettled[@]}" > conflicts.txt
    exit 2
fi

git rm -r -q -f --ignore-unmatch .github/workflows >/dev/null
git checkout "$before" -- .github/workflows

repair() {
    python3 scripts/fork_locale.py &&
    python3 scripts/i18n.py generate >/dev/null &&
    { python3 scripts/build_fonts.py --check >/dev/null 2>&1 || python3 scripts/build_fonts.py >/dev/null; } &&
    python3 scripts/i18n.py check &&
    python3 scripts/build_fonts.py --check
}
if ! repair; then
    git reset -q --hard "$before"
    exit 4
fi
git add -A -- locales include/openosc/i18n src/i18n src/ui/fonts test/test_i18n scripts/tests
git commit -q --no-edit
