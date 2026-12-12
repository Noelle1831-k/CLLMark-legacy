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
ln -s ../key in/link;refuse 2 capacity in --key key
printf 'CLI tests passed\n'
