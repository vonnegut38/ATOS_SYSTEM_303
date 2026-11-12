import sys,os
sys.path.insert(0,os.path.join(os.path.dirname(os.path.abspath(__file__)),"..","tools"))
from install_demos import Volume
v=Volume(sys.argv[1]); n=int(sys.argv[2])
pick=v._alloc(n)
for i,c in enumerate(pick): v._set_fat(c, pick[i+1] if i+1<len(pick) else 0xFFFF)
v.close(); print("lost chain",len(pick),pick[:3])
