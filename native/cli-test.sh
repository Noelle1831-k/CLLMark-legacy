#!/usr/bin/env bash
set -euo pipefail
bin=$(realpath build/cllmark)
work=$(mktemp -d /tmp/cll-native.XXXXXXXXXX); cd "$work"
trap 'cd /; [[ $work == /tmp/cll-native.?????????? ]] && rm -rf -- "$work"' EXIT
printf '0123456789abcdef' > key
printf '0123456789abcdef!' > wrong
printf '\0id\377' > msg
mkdir in
for i in {1..8};do for j in {1..60};do echo "answer = 6 * 7";done > "in/file$i.py";done
printf 'unrelated\n' > in/note
cp -r in frozen
"$bin" capacity in --key key
"$bin" embed in --key key --payload msg --out out
"$bin" extract out --key key | cmp - msg
diff -r in frozen; cmp in/note out/note
refuse(){ local want=$1;shift;local code=0; "$bin" "$@" >result 2>error || code=$?; [[ $code == "$want" && ! -s result ]]; }
refuse 1 extract out --key wrong
refuse 1 extract in --key key
refuse 2 embed in --key key --payload msg --out out
refuse 2 embed in --key key --payload msg --out in/sub
refuse 2 embed in --key in/note --payload msg --out leak
refuse 3 embed in --key key --payload msg --out budget --max-edits 0
[[ ! -e budget && ! -e leak && ! -e in/sub ]]
refuse 2 embed in --key key --payload msg --out broken --check /bin/false
[[ ! -e broken ]]
cat > check <<'CHECK'
#!/bin/sh
set -e
test -f file1.py
touch build-artifact
CHECK
chmod +x check
"$bin" embed in --key key --payload msg --out tested --check "$work/check"
[[ ! -e tested/build-artifact ]]
diff -r tested out
# Change the observed carrier count on disk, without passing the original length.
"$bin" embed in --key key --mode bch --payload msg --out sync
cp -r sync plus
cp -r sync minus
head -n 4 in/file1.py > plus/file1.py
cat sync/file1.py >> plus/file1.py
tail -n +5 sync/file1.py > minus/file1.py
for tree in plus minus; do
    refuse 1 extract "$tree" --key key --mode bch
    "$bin" extract "$tree" --key key --repair-sync | cmp - msg
    refuse 1 extract "$tree" --key wrong --mode bch --repair-sync
done
refuse 2 capacity in --key key --repair-sync
refuse 2 embed in --key key --payload msg --out invalid --repair-sync
refuse 2 extract sync --key key --mode rs --repair-sync
"$bin" extract out --key key --mode voyager --repair-sync | cmp - msg

"$bin" capacity in --key key --stripes 1 --parity-stripes 1
"$bin" capacity in --key key --stripes 2 --parity-stripes 1
"$bin" capacity in --key key --parity-stripes 5 --stripes 6
for p in -1 0 6 7 2x 999999999999; do
    refuse 2 capacity in --key key --stripes 6 --parity-stripes "$p"
done
refuse 2 capacity in --key key --stripes 6 --parity-stripes
refuse 2 capacity in --key key --stripes 1 --parity-stripes 2
refuse 2 capacity in --key key --stripes 1 --parity-stripes 0
refuse 2 capacity in --key key --stripes 0 --parity-stripes 1
refuse 2 capacity in --key key --stripes 65 --parity-stripes 2
refuse 2 embed in --key key --payload msg --out invalid --stripes 6 --parity-stripes 6
refuse 2 extract out --key key --parity-stripes 2
[[ ! -e invalid ]]
mkdir bundle
for i in {1..6}; do cat in/file{1..8}.py > "bundle/$i.py"; done
for p in 2 3; do
    args=(--mode bch --stripes 6 --parity-stripes "$p")
    "$bin" embed bundle --key key --payload msg --out "bundle$p" "${args[@]}"
    "$bin" extract "bundle$p" --key key "${args[@]}" | cmp - msg
    refuse 1 extract "bundle$p" --key wrong "${args[@]}"
    refuse 1 extract "bundle$p" --key key --mode bch --stripes 6
done

# Count physical line numbers, not flipped bits or individual substitutions.
mkdir flow-src
for i in {1..45}; do
    cat <<SRC
int f$i(void) {
    int cnt = 1;
    int idx = 2;
    int tmp = cnt + idx;
    cnt++;
    if (cnt < idx) ++idx;
    return tmp + cnt + idx;
}
SRC
done > flow-src/sample.c
flow_args=(--key key --style flow)
cap=$("$bin" capacity flow-src "${flow_args[@]}")
printf '%s\n' "$cap"
for field in rename mirror update schedule commute; do
    [[ $cap =~ (^|[[:space:]])$field=[1-9][0-9]*([[:space:]]|$) ]]
done
flow_embed=(embed flow-src "${flow_args[@]}" --payload msg)
refuse 3 "${flow_embed[@]}" --out no-lines --max-lines 0
[[ ! -e no-lines ]]
report=$("$bin" "${flow_embed[@]}" --out flow-out --max-lines 360)
printf '%s\n' "$report"
[[ $report =~ (^|[[:space:]])changed_lines=([0-9]+)([[:space:]]|$) ]]
reported=${BASH_REMATCH[2]}
# Compare by line index even when declarations move. A diff hunk may instead
# align identical lines from adjacent functions and undercount these changes.
changed_lines() {
    awk 'NR==FNR {before[FNR]=$0; n=FNR; next}
              before[FNR]!=$0 {changed++}
              END {if (FNR!=n || !changed) exit 1; print changed}' \
              flow-src/sample.c "$1"
}
actual=$(changed_lines flow-out/sample.c)
[[ $reported == "$actual" ]]
# Ensure this fixture actually exercised a multi-line rename.
grep -Eq '(^|[^[:alnum:]_])(count|index|temp)([^[:alnum:]_]|$)' flow-out/sample.c
"$bin" extract flow-out "${flow_args[@]}" | cmp - msg
refuse 1 extract flow-out --key key --style stable
refuse 2 extract flow-out "${flow_args[@]}" --max-lines 360
"$bin" "${flow_embed[@]}" --out exact-lines --max-lines "$actual"
diff -r flow-out exact-lines
refuse 3 "${flow_embed[@]}" --out short-lines --max-lines "$((actual-1))"
[[ ! -e short-lines ]]

# Semantic must count only the five high-level carriers on this mixed fixture.
semantic_args=(--key key --style semantic)
cap=$("$bin" capacity flow-src "${semantic_args[@]}")
printf '%s\n' "$cap"
sum=0
for field in rename mirror update schedule commute; do
    [[ $cap =~ (^|[[:space:]])$field=([1-9][0-9]*)([[:space:]]|$) ]]
    sum=$((sum + BASH_REMATCH[2]))
done
[[ $cap =~ (^|[[:space:]])sites=$sum([[:space:]]|$) ]]
semantic_embed=(embed flow-src "${semantic_args[@]}" --payload msg)
report=$("$bin" "${semantic_embed[@]}" --out semantic-out)
printf '%s\n' "$report"
actual=$(changed_lines semantic-out/sample.c)
[[ $report =~ (^|[[:space:]])changed_lines=$actual([[:space:]]|$) ]]
"$bin" extract semantic-out "${semantic_args[@]}" | cmp - msg
"$bin" extract semantic-out "${semantic_args[@]}" --repair-sync | cmp - msg
refuse 1 extract semantic-out "${flow_args[@]}"
refuse 2 extract semantic-out "${semantic_args[@]}" --mode rs --repair-sync
"$bin" "${semantic_embed[@]}" --out semantic-exact --max-lines "$actual" --check /bin/true
diff -r semantic-out semantic-exact
refuse 3 "${semantic_embed[@]}" --out semantic-short --max-lines "$((actual-1))"
refuse 2 "${semantic_embed[@]}" --out semantic-rejected --check /bin/false
[[ ! -e semantic-short && ! -e semantic-rejected ]]

# Explicit RS repair is allowed for flow only. Reformat every marked return.
mkdir reflow-src
for i in {1..480}; do echo "function f$i(x){return call(x);}"; done > reflow-src/sample.js
"$bin" embed reflow-src "${flow_args[@]}" --mode rs --payload msg --out reflow-out
"$bin" extract reflow-out "${flow_args[@]}" --mode rs | cmp - msg
grep -Fq 'return (call(x));' reflow-out/sample.js
sed -i 's/return (call(x));/return (\n call(x));/g' reflow-out/sample.js
refuse 1 extract reflow-out "${flow_args[@]}" --mode rs
"$bin" extract reflow-out "${flow_args[@]}" --mode rs --repair-sync | cmp - msg
refuse 1 extract reflow-out --key wrong --style flow --mode rs --repair-sync

ln -s ../key in/link;refuse 2 capacity in --key key
printf 'CLI tests passed\n'

# Unit protocol: exactly one 4-byte message, even when each file/function
# is far below capacity. No per-part headers and no cross-sample bundling.
mkdir project
for name in left right; do
    {
        echo "int $name(int alpha){"
        for i in {1..51}; do echo 'alpha = 7;'; done
        echo 'return 7;}'
    } > "project/$name.c"
done
cat project/*.c > submission.c
printf '\000\377\003\004' > complete
refuse 3 embed project/left.c --style orbit --key key --payload complete --out small.c
"$bin" embed project --style orbit --key key --payload complete --out marked-project | grep -q 'mode=compact'
"$bin" extract marked-project --style orbit --key key | cmp - complete
refuse 1 extract marked-project/left.c --style orbit --key key
refuse 1 extract marked-project/right.c --style orbit --key key
"$bin" embed submission.c --style orbit --key key --payload complete --out standalone.c | grep -q 'mode=compact'
mv standalone.c renamed.c
"$bin" extract renamed.c --style orbit --key key | cmp - complete
refuse 1 extract renamed.c --style orbit --key wrong --recover-compact
refuse 2 extract renamed.c --style flow --key key --recover-compact
refuse 2 embed submission.c --style orbit --key key --payload complete --out renamed.c
refuse 2 embed submission.c --style orbit --key key --payload complete --out changed.cpp
refuse 3 embed submission.c --style orbit --key key --payload complete --out limit.c --max-lines 0
refuse 2 embed submission.c --style orbit --key key --payload complete --out rejected.c --check /bin/false
[[ ! -e rejected.c && ! -e limit.c ]]
