#!/usr/bin/env bash
# Compare smoke_runner per_case.jsonl in input order, including repeated IDs.
set -euo pipefail
[[ $# == 3 ]] || { echo "usage: $0 audit.tsv CLEAN_REPORT_ROOT MARKED_REPORT_ROOT" >&2; exit 2; }
rows() {
    for cohort in projects projects_model_b; do
        awk -F'"' -v c="$cohort" '
            $2!="task_id"||$10!="lang"||$14!="case_id"||$22!="verdict"{exit 2}
            {print c "/" $4 "/" $12 "\t" $16 "\t" $24}
        ' "$1/$cohort/per_case.jsonl"
    done
}
d=$(mktemp -d); trap 'rm -f "$d/before" "$d/after"; rmdir "$d"' EXIT
rows "$2" > "$d/before"; rows "$3" > "$d/after"
paste "$d/before" "$d/after" | awk -F'\t' '
    NR==FNR {if (FNR>1) status[$1]=$8;next}
    $1!=$4||$2!=$5||!($1 in status)||NF!=6 {print "mismatched rows",$0 >"/dev/stderr";bad++;exit 2}
    {
        all++;seen[$1]=1;delta+=($3!=$6)
        if (status[$1]=="insufficient")next
        if(status[$1]!~/^(voyager|bch|rs|compact)$/) {bad++;exit 2}
        n++;units[$1]=1;ac+=($3=="AC");marked+=($6=="AC")
        if($3!="AC")b[$1]=1
        if($6!="AC")a[$1]=1
        if($3!=$6) {print "change",$0 >"/dev/stderr";changes++}
        if($3=="AC" && $6!="AC")lost++
    }
    END{
        for(i in units){before+=!b[i];after+=!a[i];lostunits+=(!b[i]&&a[i])}
        print "units",length(seen),"all_cases",all,"all_verdict_changes",delta+0
        print "marked_units",length(units),"cases",n,"clean_AC",ac,"marked_AC",marked,"lost_AC",lost+0,"changes",changes+0
        print "full_pass_before",before,"full_pass_after",after,"lost_units",lostunits+0
        if(length(status)!=length(seen)||bad)exit 2
        if(lost)exit 1
    }
' "$1" -
