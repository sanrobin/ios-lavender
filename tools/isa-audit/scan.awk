# Classify instructions requiring features absent on Kryo 2xx Gold (ARMv8.0+AES/SHA1/SHA2/CRC32).
# Works on GNU objdump (addr: word \t mnem \t ops) and llvm-objdump (addr: \t mnem \t ops).
{
  n = split($0, f, "\t"); if (n < 2) next
  if (f[1] !~ /^ *[0-9a-f]+:/) next
  i = 2; if (f[2] ~ /^[0-9a-f]{8} *$/) i = 3
  m = f[i]; gsub(/ /, "", m); ops = (i < n) ? f[i+1] : ""
  if (m ~ /^\.inst/ || m == "") next
  cls = ""
  if (m ~ /^(cas(a|l|al)?[bh]?|casp(a|l|al)?|swp(a|l|al)?[bh]?|(ld|st)(add|clr|eor|set|smax|smin|umax|umin)(a|l|al)?[bh]?)$/) cls = "LSE"
  else if (m ~ /^sqrdml[as]h2?$/) cls = "RDM"
  else if (m ~ /^(s|u|us|su)dot$/) cls = "DOTPROD"
  else if (m ~ /^(ldapr[bh]?|ldapur(s?[bh]|sw)?|stlur[bh]?)$/) cls = "LRCPC"
  else if (m ~ /^(pac(i|d)[ab]|pac(i|d)z[ab]|aut(i|d)[ab]|aut(i|d)z[ab]|xpac[id]|pacga|reta[ab]|bra[ab]z?|blra[ab]z?|ereta[ab]|ldra[ab])$/) cls = "PAC-nonhint"
  else if (m ~ /^(paci[ab]sp|auti[ab]sp|paci[ab]z|auti[ab]z|paci[ab]1716|auti[ab]1716|xpaclri)$/) cls = "PAC-hint(NOP)"
  else if (m == "bti") cls = "BTI-hint(NOP)"
  else if (m == "fjcvtzs") cls = "JSCVT"
  else if (m ~ /^(fcmla|fcadd)$/) cls = "FCMA"
  else if (m == "dc" && ops ~ /cvap|cvadp/) cls = "DPB"
  else if (m ~ /^(cfinv|rmif|setf8|setf16|axflag|xaflag)$/) cls = "FLAGM"
  else if (m ~ /^frint(32|64)[xz]$/) cls = "FRINTTS"
  else if (m ~ /^(sb|ssbb|pssbb)$/) cls = "SB"
  else if (m ~ /^(bfcvt|bfcvtn2?|bfdot|bfmmla|bfmlal[bt]|smmla|ummla|usmmla)$/) cls = "BF16/I8MM"
  else if (m ~ /^(sha512h2?|sha512su[01]|eor3|rax1|xar|bcax|sm3.*|sm4.*)$/) cls = "SHA3/SHA512/SM"
  else if (m ~ /^(fml[as]l2?)$/) cls = "FHM"
  else if (m ~ /^(irg|gmi|stz?2?g|ldg|addg|subg|subps?|stgp|wfet|wfit|cpy.*|set[pme].*)$/ && m !~ /^set[pme]$/) cls = "MTE/MOPS/WFxT"
  else if (m ~ /^f/ && m !~ /^fcvt[ln]?2?$/ && ops ~ /(^|[ ,{])(h[0-9]+|v[0-9]+\.[48]h)/) cls = "FP16"
  if (cls != "") { c[cls]++; if (c[cls] <= 3) ex[cls] = ex[cls] "\n    " FILENAME ":" FNR ": " m " " ops }
  if (m ~ /^(mrs|msr)$/) { r = ops; sub(/^[^,]*, */, "", r); if (m == "msr") { r = ops; sub(/,.*/, "", r) } sysreg[m " " r]++ }
}
END {
  for (k in c) printf "%-16s %6d%s\n", k, c[k], ex[k]
  for (k in sysreg) printf "SYSREG %-28s %d\n", k, sysreg[k]
}
