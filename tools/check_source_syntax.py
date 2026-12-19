"""Developer C grammar check only. NOT a kernel build or an execution test.

Strips system includes, preprocesses with MSVC, and parses with pycparser.
The small typedef prelude resolves type names only; Linux API semantics,
linking, warnings and concurrent behavior still require the ARM64 guest.
"""
from pathlib import Path
import re
import subprocess
import sys
import tempfile
from pycparser import c_parser

ROOT = Path(__file__).resolve().parents[1]
PRELUDE = r'''
typedef unsigned long size_t;
typedef long ssize_t;
typedef long long loff_t;
typedef unsigned int dev_t;
typedef unsigned char u8;
typedef unsigned int __poll_t;
typedef unsigned int uint32_t;
typedef unsigned long long uint64_t;
typedef unsigned char uint8_t;
typedef int pthread_t;
typedef int pthread_barrier_t;
typedef int pthread_mutex_t;
typedef int atomic_int;
typedef int sig_atomic_t;
typedef int pid_t;
typedef int FILE;
typedef int poll_table;
typedef int wait_queue_head_t;
#define __user
#define __init
#define __exit
#define module_param(...)
#define MODULE_PARM_DESC(...)
#define MODULE_LICENSE(...)
#define MODULE_DESCRIPTION(...)
#define MODULE_AUTHOR(...)
#define module_init(...)
#define module_exit(...)
#define container_of(a,b,c) ((b *)(a))
#define KERNEL_VERSION(a,b,c) (((a)<<16)+((b)<<8)+(c))
#define LINUX_VERSION_CODE KERNEL_VERSION(6,12,0)
#define UINT32_C(x) x##U
'''

def main():
    if len(sys.argv) != 2:
        raise SystemExit('usage: python check_source_syntax.py path/to/cl.exe')
    compiler = sys.argv[1]
    files = [ROOT/'sbpipe.c', *sorted((ROOT/'tests').glob('*.c'))]
    for source in files:
        variants = [False, True] if source.name == 'sbpipe.c' else [False]
        for mutant in variants:
            text = re.sub(r'^\s*#include[^\n]*', '', source.read_text('utf-8'), flags=re.M)
            with tempfile.TemporaryDirectory() as tmp:
                path = Path(tmp)/'grammar.c'
                path.write_text(PRELUDE + ('\n#define SBPIPE_BAD_WAIT\n' if mutant else '\n') + text, encoding='utf-8')
                p = subprocess.run([compiler, '/nologo', '/EP', '/TC', str(path)], capture_output=True)
                if p.returncode:
                    raise RuntimeError(p.stderr.decode(errors='replace'))
                c_parser.CParser().parse(p.stdout.decode('utf-8-sig').replace('\r\n','\n'), filename=source.name)
            print(f'PASS grammar-only {source.relative_to(ROOT)}' + (' BAD_WAIT=1' if mutant else ''))
    print('NOT CHECKED: Linux API/types, compiler warnings, module loading, real I/O or concurrency.')

if __name__ == '__main__':
    main()
