#!/usr/bin/env python3
"""SMB.SYS (system/smb_module.c) on the host against an impacket SMB2 server:
NTLMv2 logon, signed requests and verified signed replies, file operations,
8.3 names for long names.  Needs Linux (32-bit buffer addresses via
MAP_32BIT) and impacket; skipped otherwise."""
import os, subprocess, sys, tempfile, threading, time, platform
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
def main():
    try:
        from impacket import smbserver, ntlm
    except Exception:
        print("SKIP: no impacket"); return 0
    if platform.system() != "Linux":
        print("SKIP: needs Linux (MAP_32BIT)"); return 0
    tmp = tempfile.mkdtemp(prefix="smbt-"); share = os.path.join(tmp, "share"); os.makedirs(os.path.join(share, "EMPTY"))
    open(os.path.join(share, "BIG.BIN"), "wb").write(bytes(((i * 13 + (i >> 9)) & 255) for i in range(100000)))
    open(os.path.join(share, "Long file name.txt"), "w").write("dlugie nazwy -> 8.3\n")
    srv = smbserver.SimpleSMBServer(listenAddress="127.0.0.1", listenPort=4445)
    srv.addShare("ATARI", share, "t"); srv.setSMB2Support(True)
    srv.addCredential("atari", 1000, "aad3b435b51404eeaad3b435b51404ee", ntlm.compute_nthash("Atari-1985").hex())
    srv.setSMBChallenge(""); srv.setLogFile(os.path.join(tmp, "srv.log"))
    threading.Thread(target=srv.start, daemon=True).start(); time.sleep(1)
    exe = os.path.join(tmp, "smbc")
    subprocess.run(["cc", "-std=gnu11", "-I" + os.path.join(ROOT, "include"), "-I" + os.path.join(ROOT, "system"),
                    "-fsanitize=address,undefined", "-o", exe, os.path.join(HERE, "smb_client_host.c"),
                    os.path.join(ROOT, "system", "smb_crypto.c")], check=True)
    out = subprocess.run([exe, "4445", "Atari-1985"], capture_output=True, text=True, timeout=120).stdout
    print(out)
    want = ["readback 1", "big 1", "long read 20", "LONGFI~1.TXT", " conn 1", "op 6 \\NEWDIR                  -> -3"]
    bad = [w for w in want if w not in out]
    moved = os.path.join(share, "NEWDIR", "MOVED.TXT")
    exp = bytearray((i * 7 + 3) & 255 for i in range(3000)); exp[100:110] = b"ABCDEFGHIJ"
    if not os.path.exists(moved) or open(moved, "rb").read() != bytes(exp): bad.append("MOVED.TXT")
    if os.path.exists(os.path.join(share, "EMPTY")) or os.path.exists(os.path.join(share, "ATOSTEST.TXT")): bad.append("delete/move")
    if bad: print("FAIL", bad); return 1
    print("PASS"); return 0
if __name__ == "__main__":
    sys.exit(main())
