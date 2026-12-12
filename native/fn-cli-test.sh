#!/usr/bin/env bash
set -euo pipefail
bin=$(realpath build/fnmark)
work=$(mktemp -d /tmp/cll-fn.XXXXXXXXXX)
trap '[[ $work == /tmp/cll-fn.?????????? ]] && rm -rf -- "$work"' EXIT
cd "$work"
printf 'test-only-key-abcdefghijkl' > k
printf 'different-test-key-abcdefg' > wrong
{
    echo 'int f(int x){'
    for i in {1..110}; do echo 'x = 17;'; done
    echo 'return x;}'
} > isolated.c
printf 'int untouched(){return 9;}\n' > first.c
cat first.c isolated.c > input.c
"$bin" list input.c | grep -q '^1[[:space:]]'
"$bin" capacity input.c --index 1 | grep -q 'bits=32 tag=64'
"$bin" embed input.c --index 1 --id 0102abcd --key k --context test > marked.c
head -1 marked.c | cmp - first.c
tail -n+2 marked.c > detached.c
"$bin" extract detached.c --key k --context test | grep -qx 'bits=32 id=0102abcd evidence=strict'
check_exit(){ local expected=$1; shift; local rc=0; "$bin" "$@" > result 2> err || rc=$?; [[ $rc = "$expected" && ! -s result ]]; }
check_exit 1 extract detached.c --key wrong --context test --repair
check_exit 2 extract marked.c --key k
check_exit 2 embed isolated.c --id f --key k
check_exit 2 capacity isolated.c --bits 0
check_exit 3 embed first.c --id deadbeef --key k
check_exit 2 extract marked.c --index 1 --key k --tag 16 --repair
printf 'int main(){return f(1)!=17 || untouched()!=9;}\n' >> marked.c
cc -std=c11 -O2 marked.c -o test-c
./test-c
