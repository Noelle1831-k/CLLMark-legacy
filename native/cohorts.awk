# Usage: awk -v scope=files|projects -f cohorts.awk 32bit.tsv 128bit.tsv
# Refuse mixed/legacy cohorts, duplicated IDs or a different population per payload.
BEGIN {
    FS=OFS="\t"
    if (ARGC!=3 || (scope!="files" && scope!="projects")) fail("need scope and two audit files")
    groups=split(scope=="files" ? "generated gen_flash gen_v3 gen_v4" : "projects projects_model_b", order, " ")
    for (i=1; i<=groups; ++i) allowed[order[i]]=1
}
function fail(msg) {bad=1; print msg, FILENAME, FNR > "/dev/stderr"; exit 2}
FNR==1 {
    if ($1!="id" || $8!="status" || NF!=18 || $18!="normalized") fail("bad header")
    ++run; next
}
{
    if (split($1,id,"/")!=3 || !(id[1] in allowed) || id[2]=="" || id[3]!~/^(c|cpp|js|py)$/ || seen[run,$1]++)
        fail("unexpected or duplicate unit")
    if (scope=="files" && ($2!=1 || id[2]!~/^[0-9]+$/)) fail("not a single file")
    if (run==2 && (!((1,$1) in seen) || counts[$1]!=$2)) fail("unmatched unit")
    counts[$1]=$2
    ok=($8!="insufficient")
    if (NF!=(ok?18:8) || (ok && $8!~/^(voyager|rs|bch|compact)$/)) fail("bad audit status")
    ++n[run,id[1]]; ++n[run,"total"]
    hits[run,id[1]]+=ok; hits[run,"total"]+=ok
}
END {
    if (bad) exit 2
    if (run!=2 || n[1,"total"]!=n[2,"total"]) fail("mismatched inventories")
    for (i=1;i<=groups;++i) if (!n[1,order[i]]) fail("missing cohort " order[i])
    print "cohort","units","full32","full128"
    order[++groups]="total"
    for (i=1;i<=groups;++i) {
        g=order[i]; print g,n[1,g],hits[1,g],hits[2,g]
    }
}
