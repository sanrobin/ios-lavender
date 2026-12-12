# ARGV: resolvers.txt then one .dis. For each resolver, decode adrp/add pairs, the commpage byte, the tst bit and csel cond.
FNR==NR { if ($1==lib) R[$6]=$2; next }
{ a=$1; sub(/:$/,"",a); sub(/^ */,"",a); L[FNR]=$0; A["0x" a]=FNR }
END { for (r in R) { if (!(r in A)) { print "MISSING", R[r], r; bad++; continue }
    n=A[r]; cp=""; bit=""; cond=""; delete reg
    for (k=n; k<n+16; k++) { split(L[k],f,"\t"); m=f[3]; o=f[4]
      if (m=="movk" && o ~ /#0xc0/) { cp=o; sub(/.*#/,"",cp) }
      if (m=="adrp") { split(o,p,", "); pg[p[1]]=strtonum(p[2]) }
      if (m=="add" && o ~ /#0x/) { split(o,p,", "); v=p[3]; sub(/#/,"",v); reg[p[1]]=pg[p[2]]+strtonum(v) }
      if (m=="tst") { bit=o; sub(/.*#/,"",bit) }
      if (m=="csel") { split(o,p,", "); cond=p[4]; sub(/\t.*/,"",cond); t1=reg[p[2]]; t2=reg[p[3]] }
      if (m=="ret") break }
    key=cp " tst" bit " " cond; pat[key]++
    if (cp=="0xc023" && bit=="0x2" && cond=="eq") { printf "NOLSE 0x%x LSE 0x%x %s\n", t1, t2, R[r] > OUT } else if (other++<5) print "OTHER", R[r], key }
  for (k in pat) print "PATTERN", k, pat[k] }
