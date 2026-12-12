#!/usr/bin/env bash
set -euo pipefail
bin=$(realpath build)
summary=$(realpath cohorts.awk)
dir=$(mktemp -d /tmp/cll-scope.XXXXXXXXXX)
trap 'cd /; [[ $dir == /tmp/cll-scope.?????????? ]] && rm -rf -- "$dir"' EXIT
cd "$dir"
export OMP_NUM_THREADS=1
reject() { local code=0; "$@" >/dev/null 2>err || code=$?; [[ $code == 2 ]]; }
for path in generated gen_flash/c gen_v3 gen_v4 gen gen_extra solutions; do
    mkdir -p "$path/p00001"
    printf 'int f(void){return 1;}\n' > "$path/p00001/sol.c"
done
cp solutions/p00001/{sol,ref}.c
cp generated/p00001/{sol,ref}.c
# An accidental solutions/ or gen*/ glob would see valid but off-protocol files.
"$bin/audit" . 1 auto orbit 4 marked > files
"$bin/audit" . 1 auto orbit 16 > long
"$bin/unit-replay" . 1 marked < files >/dev/null
awk -v scope=files -f "$summary" files long | grep -qx $'total\t4\t0\t0'
"$bin/audit" . 1 auto orbit 4 --legacy-files > old
grep -q '^solutions/0/c' old
reject "$bin/unit-replay" . 1 marked < old
reject awk -v scope=files -f "$summary" old long
sed '$d' long > partial
reject awk -v scope=files -f "$summary" files partial
{ cat long; tail -1 long; } > duplicate
reject awk -v scope=files -f "$summary" files duplicate
reject "$bin/audit" . 2 auto flow 4
for group in projects projects_model_b other; do
    for lang in c cpp js py; do
        mkdir -p "$group/p1/$lang/src"
        cp generated/p00001/sol.c "$group/p1/$lang/src/a.c"
        cp generated/p00001/sol.c "$group/p1/$lang/src/b.c"
    done
done
"$bin/audit" . 0 auto orbit 4 > projects.tsv
"$bin/audit" . 0 auto orbit 16 > long-projects.tsv
awk -v scope=projects -f "$summary" projects.tsv long-projects.tsv | grep -qx $'total\t8\t0\t0'
awk -F'\t' 'NR>1 && $2!=2 {exit 1}' projects.tsv
mv gen_v4 excluded
reject "$bin/audit" . 1 auto orbit 4
echo 'Benchmark scope tests passed'
