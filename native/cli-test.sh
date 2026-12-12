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

ln -s ../key in/link;refuse 2 capacity in --key key
printf 'CLI tests passed\n'
