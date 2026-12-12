# Compare full run_suite.py stdout logs (not --resume). It reports counts,
# not an ordered list of outcomes. Never infer case-level parity from totals.
BEGIN {FS="\""}
function number(s) {gsub(/[^0-9]/,"",s);return s+0}
$2=="submissions" {expected[FILENAME]=number($3);next}
$2=="finished" {finished[FILENAME]=number($3);next}
$2=="done" {
    if($6!="problem"||$10!="src"||$14!="verdict"||$18!="passed"||$20!="cases") {bad++;next}
    id=$8 "/" $12; passed=number($19); cases=number($21)
    if(++seen[FILENAME,id]!=1)bad++
    n[FILENAME]++;total[FILENAME]+=cases;score[FILENAME]+=passed;ok[FILENAME]+=($16=="AC")
    if(NR==FNR){orig[id]=$16;p[id]=passed;c[id]=cases;next}
    if(!(id in orig)){bad++;next}
    if(orig[id]!=$16||p[id]!=passed||c[id]!=cases){
        print id,orig[id],p[id],c[id],"->",$16,passed,cases > "/dev/stderr"
        changes++
    }
    lost+=(orig[id]=="AC"&&$16!="AC");drop+=(passed<p[id]);matched++
}
END {
    for(i=1;i<=2;i++) {
        f=ARGV[i];if(!n[f]||n[f]!=expected[f]||n[f]!=finished[f]||n[f]!=matched)bad++
        print f,"submissions",n[f],"AC",ok[f],"case_total",total[f],"case_passed",score[f]
    }
    print "matched",matched,"changed",changes+0,"lost_AC",lost+0,"lower_pass_count",drop+0
    if(bad)exit 2
    if(lost||drop)exit 1
}
