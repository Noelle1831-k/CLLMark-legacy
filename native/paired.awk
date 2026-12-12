# Compare *complete* baseline/candidate audit logs. Attack comparisons use
# only IDs embedded by both styles. Capacity predictions are not write tests.
# Usage: awk -f paired.awk stable.tsv flow.tsv
BEGIN {
    FS=OFS="\t"
    if (ARGC!=3) {bad=1;exit 2}
}
FNR==1 {
    if ($1!="id" || NF!=18 || $18!="normalized" || (++headers==2 && $0!=header)) bad=1
    header=$0
    for (j=14;j<=18;j++) attack[j]=$j
    next
}
{
    v=NR==FNR?1:2
    ok=($8!="insufficient")
    if (!$1 || NF!=(ok?18:8) || (ok && $8!~/^(bch|rs|voyager|compact)$/) || seen[v,$1]++) {bad=1;next}
    n[v]++; sites[v]+=$3; written[v]+=ok
    maxbytes=$4
    if ($5>maxbytes) maxbytes=$5
    if ($6>maxbytes) maxbytes=$6
    if ($8=="compact" && maxbytes<4) maxbytes=4
    for (k=4;k<=32;k*=2) capacity[v,k]+=(maxbytes>=k)
    if (v==1) {
        files[$1]=$2; base[$1]=ok
        for (j=14;j<=18;j++) original[$1,j]=$j
        next
    }
    if (!($1 in base) || $2!=files[$1]) {bad=1;next}
    gain+=ok&&!base[$1]; loss+=!ok&&base[$1]
    if (ok && base[$1]) {
        common++
        for (j=14;j<=18;j++) {
            before[j]+=original[$1,j]; after[j]+=$j
            better[j]+=($j>original[$1,j]); worse[j]+=($j<original[$1,j])
        }
    }
}
END {
    if (bad || headers!=2 || !n[1] || n[1]!=n[2]) {
        print "invalid or unmatched audit rows" > "/dev/stderr"; exit 2
    }
    print "units",n[1],"new",gain+0,"lost",loss+0,"common",common+0
    print "metric","baseline","candidate"
    print "sites",sites[1],sites[2]
    print "written",written[1],written[2]
    for (k=4;k<=32;k*=2) print "predicted_" k,capacity[1,k],capacity[2,k]
    print "attack_common","baseline","candidate","gain","loss"
    for (j=14;j<=18;j++) print attack[j],before[j]+0,after[j]+0,better[j]+0,worse[j]+0
}
