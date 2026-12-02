import gdb
import os
import sys

_here = os.path.dirname(os.path.abspath(__file__))
if _here not in sys.path:
  sys.path.insert(0, _here)

import helpers

if __name__ == "__main__":
  gdb.execute("set pagination off", to_string = True)
  gdb.execute("set confirm off",    to_string = True)

  log    = os.getenv("INSTS_FILE_PATH")
  binary = os.getenv("BINARY")
  with open(f"{log}", "r") as f:
    for l in f:
      w = l.split()
      if " -> " in l and binary in w[ 4 ]:
        helpers.do_addr(w[ 0 ], int("0x" + w[ 2 ], 0), int("0x" + w[ 2 ], 0), w[ 4 ])
      else:
        print(l)
        print("Err")

  gdb.execute("quit", to_string = True)
