import gdb
import sys
import os

_here = os.path.dirname(os.path.abspath(__file__))
if _here not in sys.path:
  sys.path.insert(0, _here)

import helpers

KCORE_PATH   = "/proc/kcore"
LINUX_PATH   = os.getenv("LINUX_PATH")
VMLINUX_PATH = os.path.join(LINUX_PATH, "vmlinux")
SAFE_PATH    = os.path.join(LINUX_PATH, "scripts/gdb")
GDB_PY_PATH  = os.path.join(SAFE_PATH,  "vmlinux-gdb.py")

if __name__ == "__main__":
  sys.path.insert(0, SAFE_PATH)

  gdb.execute("set pagination off", to_string = True)
  gdb.execute("set confirm off",    to_string = True)

  gdb.execute(f"file                    {VMLINUX_PATH}", to_string = True)
  gdb.execute(f"core-file               {KCORE_PATH}",   to_string = True)
  gdb.execute(f"add-auto-load-safe-path {SAFE_PATH}",    to_string = True)
  gdb.execute(f"source                  {GDB_PY_PATH}",  to_string = True)
  gdb.execute(f"lx-symbols              {LINUX_PATH}",   to_string = True)

  log    = os.getenv("INSTS_FILE_PATH")
  binary = os.getenv("BINARY")
  with open(f"{log}", "r") as f:
    for l in f:
      w = l.split()
      if " -> " in l and "ffffffff" in w[ 3 ]:
        helpers.do_addr(w[ 0 ], int("0x" + w[ 2 ], 0), int("0x" + w[ 3 ], 0), w[ 4 ])
      else:
        print(l)
        print("Err")

  gdb.execute("quit", to_string = True)
