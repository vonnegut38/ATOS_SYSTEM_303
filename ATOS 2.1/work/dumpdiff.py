import re,sys
t=open(sys.argv[1] if len(sys.argv)>1 else 'dbl.out').read()
blocks=t.split('echo DUMP ')[1:]
res=[]
for blk in blocks:
    tag=blk.split()[0]
    d={}
    for m in re.finditer(r'^([0-9A-F]{8}): ((?:[0-9a-f]{2} ){4})',blk,re.M):
        d.setdefault(m.group(1),int(''.join(m.group(2).split()),16))
    res.append((tag,d))
for i in range(0,len(res)-1,2):
    (tb,b),(ta,a)=res[i],res[i+1]
    print(ta,' '.join('%s:%d'%(k[-5:],a[k]-b.get(k,0)) for k in a))
