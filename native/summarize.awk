# Usage: awk -f summarize.awk LOG.tsv
BEGIN {FS="\t"}
NR==1 {if($1!="id"||$18!="normalized")exit 2;next}
{units++;clean+=$7}
$8=="insufficient" {next}
NF!=18 || $8!~/^(bch|rs|voyager|compact)$/ {errors++;next}
{marked++;wrong+=$13;sites+=$3;edits+=$9;deleted+=$14;burst+=$15;f5+=$16;f10+=$17;norm+=$18}
END {
    print "units",units,"marked",marked,"errors",errors+0,"clean_hit",clean+0,"wrong_hit",wrong+0
    print "deleted",deleted,"burst10",burst,"flip5",f5,"flip10",f10,"normalized",norm
    if(marked)printf "edits/unit %.2f, edits/sites %.2f%%\n",edits/marked,100*edits/sites
    if(errors||!units)exit 2
}
