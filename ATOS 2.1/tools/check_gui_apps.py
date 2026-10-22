"""Check the shipped native GUI image headers and relocation-free code."""
from pathlib import Path
import struct
import subprocess

from toolchain import tool

APPS = [('SYSINFO', 'sysinfo_app'), ('MONODESK', 'monodesk'), ('COUNT', 'mono_count'),
        ('NOTE', 'mono_note'), ('COMMAND', 'commander'), ('FATWRITE', 'fat_write_test'),
        ('COMTEST', 'commander_test'), ('CACHETST', 'cache_test'),
        ('TRASHTST', 'trash_test'), ('TERMTST', 'terminal_test'),
        ('PLASMA', 'plasma'),
        # DEMOS: six demoscene effects.  They were missing from this list and
        # their build rule swallowed the script's exit code, so the stock
        # libgcc __divsi3 (absolute `jsr 0x660` inside a PC-relative image)
        # shipped and killed every effect right after its window was created.
        ('DEMO_PLASMA', 'demo_plasma'), ('DEMO_TUNNEL', 'demo_tunnel'),
        ('DEMO_FLAMES', 'demo_flames'), ('DEMO_ROTOZOOM', 'demo_rotozoom'),
        ('DEMO_SCALER', 'demo_scaler'), ('DEMO_WOBBLE', 'demo_wobble'),
        # Diagnostic probe for the same startup path (make fxprobe).
        ('FXTRACE', 'fxtrace')]

for name, elf in APPS:
    p=Path('build/system')/(name+'.APP');b=p.read_bytes()
    file_size,memory,entry,stack,checksum=struct.unpack_from('>5I',b,12)
    assert b[:8]==b'ASYSAPP0' and file_size==len(b),name
    assert memory>=file_size and 32<=entry<file_size and stack>=1024,name
    assert sum(b[:28]+b[32:])&0xffffffff==checksum,name+' checksum'
    assert b[-12:-8]==b'APW2',name+' policy'
    disasm=subprocess.check_output([tool('objdump'),'-d',str(p.with_name(elf+'.elf'))],text=True)
    for line in disasm.splitlines():
        if '\tjsr ' in line or '\tjmp ' in line:
            target=line.split('\t')[-1].split()[1]
            assert target.startswith('%'),name+' absolute call: '+line
    print(f'{name}: {file_size} bytes, memory {memory}, stack {stack}; checksum/policy/PIC calls OK')
