# Print each feature hit with count of undecoded (.inst) words within +-6 lines; >=2 means embedded data.
{ L[NR]=$0 }
END { for (i=1;i<=NR;i++) { split(L[i],f,"\t"); m=f[3]; o=f[4]
  if (m ~ /^(sdot|udot|fcmla|fcadd|ldapr[bh]?|ldapur.*|stlur[bh]?|pac(i|d)[ab]|aut(i|d)[ab]|xpac[id]|pacga|bra[ab]z?|blra[ab]z?|reta[ab]|ldra[ab]|irg|gmi|stz?2?g|ldg|addg|subg|subps?|stgp|cpy.*|sha512.*|eor3|rax1|xar|bcax|cas.*|swp.*|ldadd.*|ldset.*|stadd.*)$/ || (m ~ /^f/ && m !~ /^fcvt[ln]?2?$/ && o ~ /(^|[ ,{])(h[0-9]+|v[0-9]+\.[48]h)/)) {
    d=0; for (k=i-6;k<=i+6;k++) if (L[k] ~ /\.inst/) d++; tot++; if (d>=2) data++; else { code++; print "CODE? line", i, m, o, "inst-nearby", d } } }
  print "hits", tot, "in-data", data+0, "code?", code+0 }
