#!/usr/bin/env bash
# Run only on trusted checkouts already set up by the repository test harness.
set -euo pipefail
base=$(realpath "${1:-../.benchmark-cache/real-repos}")
work=$(mktemp -d); echo "Results and temporary copies: $work"
bin=$(realpath build/cllmark)
printf 'CLLMark/public-audit-key/v1' > "$work/key"
printf 'watermark-test01' > "$work/payload"
export OPENBLAS_NUM_THREADS=1 OMP_NUM_THREADS=1
suite() (
    repo=$1; shift; check="$base/$repo/checkout"
    dir="$work/$repo"; mkdir -p "$dir/src"; cd "$dir/src"
    (cd "$check"; find "$@" -type f ! -path '*/tests/*' ! -name conftest.py \( -name '*.cpp' -o -name '*.py' -o -name '*.c' -o -name '*.js' \) -print0 | xargs -0 -r cp --parents -t "$dir/src")
    cd ..
    style=subtle; if [[ $repo == zstd ]]; then style=syntax; fi
    args=(--style "${STYLE:-$style}" --mode "${MODE:-voyager}" --key "$work/key" --context "$repo")
    "$bin" capacity src "${args[@]}"
    "$bin" embed src "${args[@]}" --payload "$work/payload" --out marked
    "$bin" extract marked "${args[@]}" | cmp - "$work/payload"
    cp -a "$check" trial
    cp -a marked/. trial/
    cd trial; mkdir -p .tmp; export TMPDIR="$PWD/.tmp"
    case "$repo" in
        networkx) "$base/$repo/env/venv/bin/python" -m pytest -q -x -n "${THREADS:-4}" -p no:cacheprovider networkx ;;
        mathjs) node_modules/.bin/mocha test/unit-tests ;;
        zstd) make -s -j"${THREADS:-4}" -C programs zstd && make -s check ;;
        cppcheck) make -s -j"${THREADS:-4}" testrunner && ./testrunner -q ;;
    esac
)
status=0
for repo in networkx mathjs zstd cppcheck;do
    case "$repo" in
        networkx) dirs=(networkx) ;;
        mathjs) dirs=(src) ;;
        zstd) dirs=(lib programs) ;;
        cppcheck) dirs=(lib cli) ;;
    esac
    echo "Testing $repo"
    suite "$repo" "${dirs[@]}" > "$work/$repo.log" 2>&1 &
    if wait $!; then echo "$repo PASS"; else echo "$repo FAIL"; status=1;fi
done
exit "$status"
