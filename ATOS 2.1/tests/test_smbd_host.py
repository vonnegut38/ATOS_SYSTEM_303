#!/usr/bin/env python3
"""SMBD.SYS (system/smbd_module.c) on the host, real sockets, a temporary
folder as drive C:.  Clients: impacket (SPNEGO/NTLMv2, unsigned) and, when
installed, smbprotocol (signed requests, compound requests, raw NTLM and
SPNEGO).  Skipped without impacket."""
import io, os, shutil, socket, subprocess, sys, tempfile, time
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
PW = "Atari-1985"
def free_port():
    s = socket.socket(); s.bind(("127.0.0.1", 0)); p = s.getsockname()[1]; s.close(); return p
def main():
    try:
        from impacket.smbconnection import SMBConnection, SessionError
    except Exception:
        print("SKIP: no impacket"); return 0
    tmp = tempfile.mkdtemp(prefix="smbd-"); share = os.path.join(tmp, "C"); os.makedirs(share)
    open(os.path.join(share, "BIG.BIN"), "wb").write(bytes(((i * 13 + (i >> 9)) & 255) for i in range(300000)))
    exe = os.path.join(tmp, "smbd_host")
    subprocess.run(["cc", "-std=gnu11", "-I" + os.path.join(ROOT, "include"), "-o", exe,
                    os.path.join(HERE, "smbd_host.c"), os.path.join(ROOT, "system", "smb_crypto.c")], check=True)
    bad = []
    def check(name, cond):
        print(("OK   " if cond else "FAIL ") + name, flush=True)
        if not cond: bad.append(name)
    port = free_port()
    srv = subprocess.Popen([exe, str(port), share, "atari", PW, "0", "60"], stdout=subprocess.PIPE, text=True)
    srv.stdout.readline()
    try:
        try:
            c = SMBConnection("MEGAST", "127.0.0.1", sess_port=port); c.login("atari", "wrong"); check("wrong password", False)
        except Exception as e:
            check("wrong password", "LOGON_FAILURE" in str(e))
        c = SMBConnection("MEGAST", "127.0.0.1", sess_port=port); c.login("ATARI", PW)
        b = io.BytesIO(); c.getFile("ATARI", "BIG.BIN", b.write)
        check("read 300000", b.getvalue() == open(os.path.join(share, "BIG.BIN"), "rb").read())
        data = bytes((i * 7) & 255 for i in range(150000))
        c.putFile("ATARI", "UP.BIN", io.BytesIO(data).read)
        check("write 150000", open(os.path.join(share, "UP.BIN"), "rb").read() == data)
        c.createDirectory("ATARI", "D"); c.rename("ATARI", "UP.BIN", "D\\X.BIN")
        check("mkdir+rename", os.path.exists(os.path.join(share, "D", "X.BIN")))
        c.putFile("ATARI", "Long name with spaces.txt", io.BytesIO(b"long").read)
        names = [f.get_longname() for f in c.listPath("ATARI", "*")]
        check("long name (kernel with VFAT)", "Long name with spaces.txt" in names and
              open(os.path.join(share, "Long name with spaces.txt"), "rb").read() == b"long")
        c.deleteFile("ATARI", "D\\X.BIN"); c.deleteDirectory("ATARI", "D")
        check("delete", not os.path.exists(os.path.join(share, "D")))
        c.logoff()
        try:
            import smbclient
            for proto in ("negotiate", "ntlm"):
                smbclient.reset_connection_cache()
                smbclient.register_session("127.0.0.1", username="atari", password=PW, port=port,
                                           require_signing=True, auth_protocol=proto)
                r = r"\\127.0.0.1\ATARI"
                with smbclient.open_file(r + r"\S.TXT", mode="wb", port=port) as f: f.write(b"signed " * 3000)
                st = smbclient.stat(r + r"\S.TXT", port=port)
                with smbclient.open_file(r + r"\S.TXT", mode="rb", port=port) as f: d = f.read()
                smbclient.remove(r + r"\S.TXT", port=port)
                check("smbprotocol %s (signed, compound)" % proto, d == b"signed " * 3000 and st.st_size == 21000)
        except ImportError:
            print("(smbprotocol not installed: signed client skipped)")
    finally:
        srv.kill()
    # an older kernel (no list_long): 8.3 only, long names refused
    port = free_port()
    srv = subprocess.Popen([exe, str(port), share, "atari", PW, "0", "20"], stdout=subprocess.PIPE, text=True,
                           env=dict(os.environ, SMBD_SHORT="1"))
    srv.stdout.readline()
    try:
        c = SMBConnection("MEGAST", "127.0.0.1", sess_port=port); c.login("atari", PW)
        try:
            c.putFile("ATARI", "Another long.txt", io.BytesIO(b"x").read); check("8.3 kernel: long name refused", False)
        except SessionError as e:
            check("8.3 kernel: long name refused", "OBJECT_NAME_INVALID" in str(e))
    finally:
        srv.kill(); shutil.rmtree(tmp, ignore_errors=True)
    print("FAIL" if bad else "PASS")
    return 1 if bad else 0
if __name__ == "__main__":
    sys.exit(main())
