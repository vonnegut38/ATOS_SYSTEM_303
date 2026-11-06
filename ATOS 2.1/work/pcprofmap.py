import struct, sys, bisect, collections
def syms(path):
    f=open(path,'rb').read()
    shoff,=struct.unpack('>I',f[32:36]); shentsize,shnum,_=struct.unpack('>HHH',f[46:52])
    secs=[struct.unpack('>IIIIIIIIII',f[shoff+i*shentsize:shoff+i*shentsize+40]) for i in range(shnum)]
    out=[]
    for s in secs:
        if s[1]!=2: continue
        st=secs[s[6]]
        for i in range(s[5]//16):
            n,v,sz,inf,oth,sh=struct.unpack('>IIIBBH',f[s[4]+i*16:s[4]+i*16+16])
            if inf&0xf==2 and v:
                out.append((v,f[st[4]+n:f.index(b'\0',st[4]+n)].decode()))
    out.sort(); return out
K=syms('build/system/kernel.elf'); KA=[a for a,_ in K]
B=syms('build/bios_mste.elf'); BA=[a for a,_ in B]
d=open(sys.argv[1],'rb').read(); n=int(sys.argv[2])
groups=collections.defaultdict(list)
for i in range(n):
    pc,sr,t=struct.unpack('>IHH',d[i*8:i*8+8])
    groups[t//1].append((pc,sr))
cnt=collections.Counter(); per=[]
def name(pc,sr):
    if not sr&0x2000: return "USER %06x"%(pc&0xfff000)
    if pc>=0xe00000 and pc<0xf00000:
        j=bisect.bisect_right(BA,pc)-1; return "bios:"+B[j][1] if j>=0 else "bios?"
    j=bisect.bisect_right(KA,pc)-1
    return K[j][1] if j>=0 and pc-K[j][0]<0x4000 else "?%x"%pc
starts=[int(x,16) for x in sys.argv[3:]]
for st in starts:
    c=collections.Counter(); tl=[]
    for i in range(n):
        pc,sr,t=struct.unpack('>IHH',d[i*8:i*8+8])
        if 0<=((t-st)&0xffff)<150:
            nm=name(pc,sr); c[nm]+=1; tl.append(((t-st)&0xffff,nm))
            cnt[nm]+=1
    print("== click at tick %x: %d samples"%(st,sum(c.values())))
    # timeline in 0.2 s buckets
    b=collections.defaultdict(collections.Counter)
    for t,nm in tl: b[t//10][nm]+=1
    for k in sorted(b): print("  %4.1fs "%(k/5), ", ".join("%s:%d"%x for x in b[k].most_common(4)))
print("== TOTAL"); 
for k,v in cnt.most_common(40): print(v,k)
