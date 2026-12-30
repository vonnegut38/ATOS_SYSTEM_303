import sys,struct,os,fs
from pyfatfs.PyFatFS import PyFatFS
img,start,size=sys.argv[1],int(sys.argv[2]),int(sys.argv[3])
with open(img,'rb') as f:
    s0=f.read(512)
    if sys.argv[4]=='ahdi':
        tot=sum(struct.unpack('>256H',s0))&0xffff
        print('ahdi checksum',hex(tot))
    f.seek(start*512); data=f.read(1)  # touch
part='p.img'
os.system(f'dd if={img} of={part} bs=512 skip={start} count={size} status=none')
fsx=PyFatFS(part)
fsx.makedir('/LongFolderName'); 
with fsx.open('/LongFolderName/hello world.txt','w') as w: w.write('x'*100000)
fsx.close()
fsx=PyFatFS(part,read_only=True)
print(fsx.listdir('/'), len(fsx.readtext('/LongFolderName/hello world.txt')), fsx.getinfo('/',namespaces=['details']).raw.get('details',{}).get('size'))
fsx.close()
