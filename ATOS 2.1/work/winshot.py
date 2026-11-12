import subprocess,ctypes,ctypes.util,os
# lista okien przez CoreGraphics (bez pyobjc)
cg=ctypes.cdll.LoadLibrary(ctypes.util.find_library("CoreGraphics"))
cf=ctypes.cdll.LoadLibrary(ctypes.util.find_library("CoreFoundation"))
cg.CGWindowListCopyWindowInfo.restype=ctypes.c_void_p
cg.CGWindowListCopyWindowInfo.argtypes=[ctypes.c_uint32,ctypes.c_uint32]
cf.CFArrayGetCount.restype=ctypes.c_long; cf.CFArrayGetCount.argtypes=[ctypes.c_void_p]
cf.CFArrayGetValueAtIndex.restype=ctypes.c_void_p; cf.CFArrayGetValueAtIndex.argtypes=[ctypes.c_void_p,ctypes.c_long]
cf.CFDictionaryGetValue.restype=ctypes.c_void_p; cf.CFDictionaryGetValue.argtypes=[ctypes.c_void_p,ctypes.c_void_p]
cf.CFStringCreateWithCString.restype=ctypes.c_void_p; cf.CFStringCreateWithCString.argtypes=[ctypes.c_void_p,ctypes.c_char_p,ctypes.c_uint32]
cf.CFNumberGetValue.argtypes=[ctypes.c_void_p,ctypes.c_int,ctypes.c_void_p]
cf.CFStringGetCString.argtypes=[ctypes.c_void_p,ctypes.c_char_p,ctypes.c_long,ctypes.c_uint32]
def S(s): return cf.CFStringCreateWithCString(None,s.encode(),0x08000100)
arr=cg.CGWindowListCopyWindowInfo(1|16,0)
k_pid,k_num,k_name=S("kCGWindowOwnerPID"),S("kCGWindowNumber"),S("kCGWindowOwnerName")
pids=subprocess.run("pgrep -f 'build-intel/src/hatari'",shell=True,capture_output=True,text=True).stdout.split()
for i in range(cf.CFArrayGetCount(arr)):
    d=cf.CFArrayGetValueAtIndex(arr,i)
    v=ctypes.c_int(0); cf.CFNumberGetValue(cf.CFDictionaryGetValue(d,k_pid),3,ctypes.byref(v)); pid=v.value
    if str(pid) in pids:
        w=ctypes.c_int(0); cf.CFNumberGetValue(cf.CFDictionaryGetValue(d,k_num),3,ctypes.byref(w))
        out="/Users/xxx/Documents/Deepseek_test/ATOS 2.1/work/sishots/user-%d.png"%w.value
        r=subprocess.run(["screencapture","-x","-o","-l",str(w.value),out],capture_output=True,text=True)
        print(pid,w.value,r.returncode,r.stderr)
