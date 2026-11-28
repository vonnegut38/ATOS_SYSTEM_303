# Compatibility harness, part 2 (VM, PIL): compare reference STE vs ATOS runs
# collected by compat_run.py and write compat/raport.html + raport.md.
import os, re, json, html
from PIL import Image, ImageChops, ImageStat
W=os.path.dirname(os.path.abspath(__file__)); OUT=W+"/compat"
run=json.load(open(OUT+"/run.json")); o=run["offs"]

def mem(txt):
    d={}
    for l in txt.splitlines():
        m=re.match(r'^([0-9A-F]{8}): ((?:[0-9a-f]{2} ){1,16})',l)
        if m:
            a=int(m.group(1),16)
            for i,b in enumerate(m.group(2).split()): d[a+i]=int(b,16)
    return d
def rd(d,a,n=4):
    v=0
    for i in range(n): v=(v<<8)|d.get(a+i,0)
    return v
def img_stats(p):
    if not os.path.exists(p): return None
    im=Image.open(p).convert("RGB")
    sm=im.resize((80,50))
    px=list(sm.get_flattened_data()) if hasattr(sm,'get_flattened_data') else list(sm.getdata()); nb=sum(1 for r,g,b in px if r+g+b>40)/len(px)
    hist=sm.convert("L").histogram(); hs=[sum(hist[i*16:(i+1)*16]) for i in range(16)]; t=sum(hs) or 1
    return {"img":sm,"nonblack":nb,"hist":[h/t for h in hs]}
def diff(a,b):
    if not a or not b: return None
    return ImageStat.Stat(ImageChops.difference(a["img"],b["img"])).mean[0]
def hsim(a,b):
    if not a or not b: return None
    return 1-sum(abs(x-y) for x,y in zip(a["hist"],b["hist"]))/2

rows=[]
for name in run["progs"]:
    d=OUT+"/"+name; r={"name":name}
    rout=open(d+"/ref.out",errors="replace").read() if os.path.exists(d+"/ref.out") else ""
    r["ref_crash"]="debug mode" in rout
    ra,rb,rc=[img_stats(d+"/ref_%s.png"%x) for x in "abc"]
    aa,ab,ac=[img_stats(d+"/atos_%s.png"%x) for x in "abc"]
    r["ref_motion"]=diff(rb,rc); r["atos_motion"]=diff(ab,ac)
    r["ref_nb"]=rc["nonblack"] if rc else None; r["atos_nb"]=ac["nonblack"] if ac else None
    r["hist_sim"]=hsim(rc,ac)
    aout=open(d+"/atos.out",errors="replace").read() if os.path.exists(d+"/atos.out") else ""
    pm=re.search(r"Panic: (.*)\n.*\naddr=([0-9a-f]+) sr=([0-9a-f]+) pc=([0-9a-f]+)",aout)
    r["panic"]=("%s addr=%s pc=%s"%(pm.group(1),pm.group(2),pm.group(4))) if pm else ""
    mm=mem(aout)
    st=None
    for f in sorted(os.listdir(d)):
        if f.startswith("atos_dump_"):
            t=open(d+"/"+f).read(); m=re.match(r"STATE ([0-9a-f]+)",t)
            if m: st=int(m.group(1),16)
    snd=re.findall(r"^03F08050: ((?:[0-9a-f]{2} ){16})",aout,re.M)
    if snd:
        b=[int(x,16) for x in snd[-1].split()]
        r["snd_sent"]=int.from_bytes(bytes(b[0:4]),"big"); r["snd_err"]=int.from_bytes(bytes(b[4:8]),"big"); r["snd_late"]=int.from_bytes(bytes(b[8:12]),"big")
    if st:
        r["frames"]=rd(mm,st+o["frames"])
        be=[]
        for i in range(o["be_n"]):
            a=st+o["be_log"]+i*o["be_size"]; n=rd(mm,a+10,2)
            if n:
                pc=rd(mm,a+4)
                if not (0x03800000<=pc<0x03900000 or 0x01a00000<=pc<0x01b00000):
                    be.append("%08x@%08x x%d"%(rd(mm,a),pc,n))
        r["be"]=be
        acc=[]
        for k,tag in (("dma_rd","R"),("dma_wr","W")):
            for reg in range(256):
                n=rd(mm,st+o[k]+2*reg,2)
                if n: acc.append("%s%02x:%d"%(tag,reg,n))
        r["dma"]=acc
        bad=st+0x10eb0
        r["dma_bad"]=("%08x@%08x x%d"%(rd(mm,bad),rd(mm,bad+4),rd(mm,bad+8))) if rd(mm,bad+8) else ""
        r["trap_lost"]=rd(mm,bad+0x10)
        if o["log_len"]>=1268:
            u=st+0x10ecc
            r["user_prot"]=rd(mm,u)>>24
            r["user_be"]=("%d, ostatni %08x@%08x"%(rd(mm,u+4),rd(mm,u+8),rd(mm,u+12))) if rd(mm,u+4) else "0"
    # verdict
    if r["ref_crash"]: v="WZORZEC NIE DZIALA"
    elif r["panic"]: v="BLAD (panika)"
    elif r.get("atos_motion") is not None and r["atos_motion"]<0.5 and (r.get("ref_motion") or 0)>=0.5: v="STOI"
    else: v="OK"
    # colours are only a hint: the reference starts the program ~45 s earlier,
    # so its shots may show another scene of the same demo
    r["verdict"]=v; rows.append(r)

def f(x,fmt="%.2f"): return "-" if x is None else (fmt%x)
md=["# Porownanie STE (wzorzec) vs ATOS tryb gry — %s\n"%run["time"],
    "| Program | Werdykt | Panika | Ruch wzorzec/ATOS | Podob. kolorow | Dzwiek (pakiety/bledy/spoz.) | Bus error (poza TOS) | Rejestry DMA |","|---|---|---|---|---|---|---|---|"]
for r in rows:
    md.append("| %s | %s | %s | %s / %s | %s | %s/%s/%s | %s | %s |"%(r["name"],r["verdict"],r["panic"] or "-",f(r.get("ref_motion")),f(r.get("atos_motion")),
        f(r.get("hist_sim")),r.get("snd_sent","-"),r.get("snd_err","-"),r.get("snd_late","-"),", ".join(r.get("be",[])) or "-",
        " ".join(x for x in r.get("dma",[]) if not re.match(r"R01:|W(01|03|05|07|0f|11|13|21|22|24):|R2[245]:",x)) or "-"))
open(OUT+"/raport.md","w").write("\n".join(md)+"\n")
h=["<!DOCTYPE html><html><head><meta charset='utf-8'><title>ATOS — zgodnosc STE</title><style>body{font-family:sans-serif;margin:20px}table{border-collapse:collapse}td,th{border:1px solid #ccc;padding:4px;vertical-align:top;font-size:13px}img{width:200px}.OK{background:#dfd}.BLAD{background:#fdd}</style></head><body>",
   "<h1>Zgodnosc STE: wzorzec (Hatari STE 68030, EmuTOS ROM) vs ATOS tryb gry</h1><p>%s</p><table><tr><th>Program</th><th>Werdykt</th><th>Wzorzec</th><th>ATOS</th><th>Szczegoly</th></tr>"%html.escape(run["time"])]
for r in rows:
    n=r["name"]; cls="OK" if r["verdict"]=="OK" else "BLAD"
    det="<br>".join(html.escape(x) for x in [
        "panika: "+(r["panic"] or "-"), "ruch: wzorzec %s, ATOS %s"%(f(r.get("ref_motion")),f(r.get("atos_motion"))),
        "podobienstwo kolorow: %s"%f(r.get("hist_sim")), "klatki VBL: %s"%r.get("frames","-"),
        "dzwiek: %s pakietow, %s bledow, %s spoznionych"%(r.get("snd_sent","-"),r.get("snd_err","-"),r.get("snd_late","-")),
        "bus error poza TOS: "+(", ".join(r.get("be",[])) or "-"), "DMA spoza STE: "+(r.get("dma_bad") or "-"),
        "utracone sledzenia: %s"%r.get("trap_lost","-"),
        "ochrona trybu uzytkownika: %s, bledy w trybie uzytkownika: %s"%(r.get("user_prot","-"),r.get("user_be","-")), "dostepy DMA: "+" ".join(r.get("dma",[]))])
    h.append("<tr class='%s'><td><b>%s</b></td><td>%s</td><td><img src='%s/ref_c.png'></td><td><img src='%s/atos_c.png'></td><td>%s</td></tr>"%(cls,n,r["verdict"],n,n,det))
h.append("</table></body></html>")
open(OUT+"/raport.html","w").write("\n".join(h))
print("\n".join(md))
