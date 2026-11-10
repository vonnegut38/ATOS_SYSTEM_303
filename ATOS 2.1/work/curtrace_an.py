import sys,re
from collections import Counter
t=open(sys.argv[1]).read()
seg=t[t.find("GO"):t.find("END") if "END" in t else len(t)]
v=[(int(a),int(b)) for a,b in re.findall(r"CURTRACE (\d+) (-?\d+)",seg)]
xs=[b for a,b in v]
print("frames",len(v),"x",xs[:1],"->",xs[-1:])
st=[xs[i+1]-xs[i] for i in range(len(xs)-1)]
print("per-frame steps",sorted(Counter(st).items()))
print("first 100:",xs[:100])
