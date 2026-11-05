import subprocess, os, time
A = "/Users/xxx/Documents/Deepseek_test/ATOS_AKTUALNY"; W = "/Users/xxx/Documents/Deepseek_test/ATOS 2.1/work"
FIFO = "/tmp/atos-gry.fifo"
subprocess.run("pkill -f drived.py; pkill -f 'hatari -c ./hatari.cfg'", shell=True); time.sleep(2)
if os.path.exists(FIFO): os.unlink(FIFO)
P = "/Users/xxx/Documents/Deepseek_test/ATOS 2.1"
for a in ([P+"/build/system/KERNEL.SYS"],[P+"/build/system/STTOS.IMG","--data"]):
    r=subprocess.run(["python3",P+"/tools/install_boot_sys.py",A+"/ATOS.img"]+a,capture_output=True,text=True); print(r.stdout.strip())
open(W + "/drive.q", "w").close()
subprocess.Popen(["/bin/zsh", A + "/URUCHOM_ATOS_GRY.command", "--cmd-fifo", FIFO], cwd=A, start_new_session=True)
for _ in range(100):
    if os.path.exists(FIFO): break
    time.sleep(0.1)
subprocess.Popen(["python3", W + "/drived.py"], start_new_session=True, stdout=subprocess.DEVNULL, stderr=open(W + "/drived.err", "w"))
print("started")
