import re, collections, subprocess, bisect
P="/Users/xxx/Documents/Deepseek_test/ATOS 2.1"
def syms(elf):
    out=subprocess.run(["/usr/local/bin/m68k-elf-nm","-n",elf],capture_output=True,text=True).stdout
    s=[]
    for l in out.splitlines():
        p=l.split()
        if len(p)==3 and p[1] in "tTwW": s.append((int(p[0],16),p[2]))
    return s
K=syms(P+"/build/system/kernel.elf")+syms(P+"/build/bios_mste.elf")+[(0x80000000,"ZZ")]; K.sort(); ka=[a for a,_ in K]
print("kernel range %x-%x"%(K[0][0],K[-1][0]))
import sys
txt=open(P+"/work/"+(sys.argv[1] if len(sys.argv)>1 else "prof.out"),errors="replace").read().splitlines()
sec=-1; per=collections.defaultdict(collections.Counter)
for l in txt:
    if "VBL counter" in l: sec+=1; continue
    m=re.search(r"Next PC: ([0-9a-f]+)",l)
    if m:
        a=int(m.group(1),16)
        if (0x20020<=a<=0x64000) or (0xE00000<=a<0xE40000):
            i=bisect.bisect_right(ka,a)-1; per[sec]["%s@%x"%(K[i][1],K[i][0])]+=1
        else: per[sec]["@%06x"%(a&0xfffff0)]+=1
ph=[(0,2,"splash"),(3,4,"menu"),(5,7,"kernel.sys"),(8,13,"shell.sys"),(14,15,"icons/video"),(16,19,"desktop.app"),(20,24,"starting desktop"),(25,44,"desktop idle"),(46,46,"cursor")] if "new" in (sys.argv[1] if len(sys.argv)>1 else "") else [(0,4,"splash"),(5,7,"menu"),(8,10,"kernel.sys"),(11,19,"shell.sys"),(20,22,"icons"),(23,39,"desktop.app"),(41,41,"cursor")]
for a,b,name in ph:
    c=collections.Counter()
    for s_ in range(a,b+1): c.update(per[s_])
    print("==",name,sum(c.values())); print("  ",c.most_common(10))
