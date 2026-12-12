# Reconstruct movz/movk constants in [0xF_FFFF_C000, 0xF_FFFF_FFFF] (iOS arm64 commpage); report offsets.
{ n=split($0,f,"\t"); if(n<3) next; i=(f[2] ~ /^[0-9a-f]{8} *$/)?3:2; m=f[i]; gsub(/ /,"",m); ops=f[i+1]
  r=ops; sub(/,.*/,"",r); gsub(/ /,"",r)
  if ((m=="mov"||m=="movz"||m=="movk") && match(ops, /#0x[0-9a-f]+/)) {
    v=strtonum(substr(ops,RSTART+1,RLENGTH-1)); sh=0
    if (match(ops,/lsl #[0-9]+/)) sh=substr(ops,RSTART+5,RLENGTH-5)+0
    if (m!="movk" || !(r in val)) val[r]=0
    mask=65535*(2^sh); val[r]=val[r]-and(val[r],mask)+v*(2^sh)
    if (val[r]>=68719460352 && val[r]<68719476736) { k=sprintf("0x%03x",val[r]-68719460352); if (!(k SUBSEP FNR-ln[r]<4)) {} cnt[k]++; if(cnt[k]<=2) ex[k]=ex[k] " " FNR }
    ln[r]=FNR
  } else if (r in val) delete val[r]
}
END { for (k in cnt) print "commpage+" k, cnt[k], "lines:" ex[k] }
