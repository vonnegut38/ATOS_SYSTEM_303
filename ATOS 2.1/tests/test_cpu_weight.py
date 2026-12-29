"""Verify the per-console CPU weighting (docs/terminal-plan.md).

Timer-C preempts the running user every tick and kernel_dispatch_ready_user()
picks the next READY process.  The weight lives in user_task_quantum() and is
applied by user_pick_ready(): a process keeps the CPU while it still owns
quantum time, so the session on screen gets 16 ticks for every 1 tick a
background session gets (a single background process earns ~5.9%).

The test extracts the two functions from kernel_exception.c and simulates the
preempt loop, so it is deterministic and does not depend on emulator timing.

Run:  python3 -m unittest discover -s tests -p "test_cpu_weight.py" -v
"""
import pathlib
import subprocess
import tempfile
import unittest

PRE = '''
#include <stdint.h>
#include <assert.h>
#define USER_PROCESS_SLOTS 3u
#define USER_PROCESS_READY 1
#define USER_PROCESS_RUNNING 2
typedef struct {uint32_t terminal,state,saved_pc,saved_usp;uint16_t saved_sr;uint8_t quantum_left,prio;} user_process_t;
static user_process_t process_table[3],*current_process;
static uint8_t next_process_slot;
static unsigned ksessions_current(void){return 0;}
'''

MAIN = '''
static unsigned run(unsigned n,unsigned ticks_total,unsigned *count){
    unsigned ticks,i;user_process_t *p;
    for(i=0;i<n;++i)count[i]=0;
    current_process=0;next_process_slot=0;
    for(ticks=0;ticks<ticks_total;++ticks){
        if(current_process)current_process->state=USER_PROCESS_READY; /* Timer-C preempt */
        p=user_pick_ready();assert(p);
        p->state=USER_PROCESS_RUNNING;current_process=p;
        ++count[p-process_table];
    }
    return 0;}
int main(void){
    unsigned c[3];
    /* NORMAL on screen vs NORMAL in the background: 16:1 (unchanged by priorities) */
    process_table[0].terminal=0;process_table[0].state=USER_PROCESS_READY;process_table[0].prio=0;
    process_table[1].terminal=1;process_table[1].state=USER_PROCESS_READY;process_table[1].prio=0;
    process_table[2].state=0;
    run(2,1700u,c);
    assert(c[0]==1600u&&c[1]==100u);   /* 16:1 over 100 slices */
    assert(c[1]>=1700u/20u);            /* background still makes progress */
    /* priorities in the session on screen: HIGH > NORMAL > LOW, LOW not starved */
    process_table[0].terminal=0;process_table[0].prio=1;process_table[0].state=USER_PROCESS_READY;
    process_table[1].terminal=0;process_table[1].prio=0;process_table[1].state=USER_PROCESS_READY;
    process_table[2].terminal=0;process_table[2].prio=2;process_table[2].state=USER_PROCESS_READY;
    run(3,5200u,c);
    assert(c[0]>c[1]&&c[1]>c[2]&&c[2]>0u);
    assert(c[0]>=c[1]*3u/2u);          /* HIGH 32 vs NORMAL 16 */
    /* a lone LOW process gets every tick */
    process_table[0].state=0;process_table[1].state=0;process_table[2].state=USER_PROCESS_READY;
    run(3,100u,c);
    assert(c[2]==100u);
    return 0;}
'''


class CpuWeight(unittest.TestCase):
    def test_on_screen_gets_16_ticks_per_background_tick(self):
        root = pathlib.Path(__file__).resolve().parents[1]
        src = (root / 'system/kernel_exception.c').read_text()
        quantum = src[src.index('#define USER_QUANTUM_ON_SCREEN'):
                      src.index('static user_process_t *user_next_ready(')]
        quantum = quantum.replace('uint32_t kdbg_low_skipped;', 'static uint32_t kdbg_low_skipped;')
        pick = src[src.index('static user_process_t *user_pick_ready('):
                   src.index('uint32_t kernel_user_take_ready(')]
        with tempfile.TemporaryDirectory() as d:
            p = pathlib.Path(d)
            (p / 't.c').write_text(PRE + quantum + pick + MAIN)
            subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror',
                            str(p / 't.c'), '-o', str(p / 't')], check=True)
            subprocess.run([str(p / 't')], check=True)


if __name__ == '__main__':
    unittest.main()
