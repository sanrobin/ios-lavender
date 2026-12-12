FNR==NR { T[strtonum($2)]="NOLSE"; T[strtonum($4)]="LSE"; next }
{ split($0,f,"\t"); a=f[1]; sub(/:$/,"",a); sub(/^ */,"",a); if (a !~ /^[0-9a-f]+$/) next; ad=strtonum("0x" a); m=f[3]
  if (ad in T) { cur=T[ad]; curad=ad; scanning=(cur=="NOLSE") }
  lse = (m ~ /^(cas(a|l|al)?[bh]?|casp(a|l|al)?|swp(a|l|al)?[bh]?|(ld|st)(add|clr|eor|set|smax|smin|umax|umin)(a|l|al)?[bh]?)$/)
  if (lse) { tot++; k=(cur==""?"before-any-target":cur); c[k]++; if (k!="LSE" && ex[k]++<4) printf "  %s line %d %s %s (fn 0x%x)\n", k, FNR, a, m, curad }
  if (scanning && lse) { nl++; if (nl<=4) printf "  LSE inside NOLSE variant 0x%x line %d\n", curad, FNR }
  if (scanning && (m=="ret" || m=="b")) scanning=0 }
END { printf "LSE total %d:", tot; for (k in c) printf " %s=%d", k, c[k]; printf "; LSE inside NOLSE prologue-to-ret: %d\n", nl+0 }
