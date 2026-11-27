#!/usr/bin/env python3
"""form_alert (AES 52) draws nothing, so it must not answer with the first
button (usually OK/Yes): that silently confirmed "overwrite?"/"delete?".  The
real case 52 branch of tos_prg.c is compiled on the host and must answer with
the LAST button (Cancel/No by convention) and name it in the console."""
import pathlib, subprocess, tempfile, sys
root = pathlib.Path(__file__).resolve().parents[1]
s = (root / 'system/tos_prg.c').read_text()
a = s.index('    case 52: {')
b = s.index('    case 112: {', a)
body = s[a:b].replace('    case 52: {', '{', 1)
# guest addresses: strings live in buf[], seen by the code at 0x1000 + offset
body = body.replace('(const char *)(uintptr_t)s', '(const char *)(buf + (s - 0x1000u))')
code = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define TOS_TPA_BASE 0x04000000u
#define TOS_TPA_TOP  0x05000000u
static char out[512];
static void tos_print(const char *t){strncat(out, t, sizeof out - strlen(out) - 1);}
static char buf[1024];
static int32_t fa(const char *str, int null_ptr, uint32_t addr_override)
{
    void *slot[2], **addrin = slot; uint32_t at = 0x1000u;
    out[0] = 0;
    strcpy(buf, str ? str : "");
    addrin[0] = null_ptr ? (void *)0 : (void *)(uintptr_t)(addr_override ? addr_override : at);
''' + body + r'''
}
int main(void)
{
    assert(fa("[1][Overwrite file?][OK|Cancel]", 0, 0) == 2);
    assert(strstr(out, "-> Cancel"));
    assert(strstr(out, "Overwrite file?"));
    assert(fa("[2][Delete?][Yes|No|Later]", 0, 0) == 3);
    assert(strstr(out, "-> Later"));
    assert(fa("[3][Done.][ OK ]", 0, 0) == 1);           /* one button: acknowledge */
    assert(strstr(out, "->  OK "));
    assert(fa(0, 1, 0) == 1);                             /* no string */
    assert(fa("[1][x][A|B]", 0, 0x00F00000u) == 1);        /* implausible address */
    assert(fa("no brackets", 0, 0) == 1);
    puts("form_alert: last button, logged");
    return 0;
}
'''
with tempfile.TemporaryDirectory() as d:
    c = pathlib.Path(d) / 't.c'; c.write_text(code)
    exe = pathlib.Path(d) / 't'
    subprocess.check_call(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                           '-fsanitize=address,undefined', str(c), '-o', str(exe)])
    subprocess.check_call([str(exe)])
