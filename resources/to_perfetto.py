
import os
import json
import argparse
import collections
import dataclasses

@dataclasses.dataclass
class Slice:
  pgd: str
  line_idx: str
  cat: str
  func: str
  X: str
  Y: str

@dataclasses.dataclass
class CurrentSlice:
  pgd: str = "0"
  line_idx: str = ""
  cat: str = ""
  func: str = ""
  X: str = ""
  Y: str = ""
  mismatch: bool = False

  def set(self, pgd, line_idx, cat, func, X, Y, mismatch = False):
    self.pgd      = pgd
    self.line_idx = line_idx
    self.cat      = cat
    self.func     = func
    self.X        = X
    self.Y        = Y
    self.mismatch = mismatch

  def reset(self):
    self.set("0", "", "", "", "", "", False)

no_slices = 0
slices    = collections.defaultdict(list)

tsc_hz_to_us = 1.0

def parse_args():
  parser = argparse.ArgumentParser(description="Generate Perfetto trace from log file")
  parser.add_argument("--vmlinux-wide", action="store_true", help="Wide vmlinux")
  parser.add_argument("--log-file", type=str, help="Path to the log file")
  parser.add_argument("--pgd", type=str, help="The perfed pgd")
  parser.add_argument("--tsc-in-hz", type=float, help="TSC frequency in Hz")
  parser.add_argument("--no-slices", type=int, help="Max no of slices")
  return parser.parse_args()

def flush_slices(slice_key, Y_end):
  global slices
  global tsc_hz_to_us

  while len(slices[ slice_key ]) >= 1:
    slice = slices[ slice_key ].pop()
    if slice.func == "":
      raise ValueError("Invalid function name")
    print_slice(slice.pgd, slice_key[ 1 ], int(slice.line_idx), slice.cat, slice.func, slice.X, Y_end)

def print_slice(pgd, async_idx, line_idx, cat, func, X, Y):
  global no_slices
  global tsc_hz_to_us

  X = float(X)
  Y = float(Y)
  if Y < X:
    Y = X
  if X != 0.0:
    slice = json.dumps({
      "pid": int(pgd, 16) >> 12,
      "tid": async_idx,
      "ph": "X",
      "line_idx": line_idx,
      "cat": cat,
      "name": func,
      "ts": X * tsc_hz_to_us,
      "dur": (Y - X) * tsc_hz_to_us,
    }, indent = "  ")
    for slice_line in slice.splitlines():
      print("  " + slice_line)
    no_slices += 1

def print_pmu_event(pgd, async_idx, X, inst_from, inst_to, data_addr, pmu_name, func):
  global tsc_hz_to_us

  slice = json.dumps({
    "pid": int(pgd, 16) >> 12,
    "tid": async_idx,
    "ph": "i",
    "s": "g",
    "cat": pmu_name,
    "name": func,
    "ts": float(X) * tsc_hz_to_us,
    "args": {
      "from": inst_from,
      "to": inst_to,
      "data_addr": data_addr
    }
  }, indent = "  ")
  for slice_line in slice.splitlines():
    print("  " + slice_line)

def print_brk_event(pgd, async_idx, X, inst, func):
  global tsc_hz_to_us

  slice = json.dumps({
    "pid": int(pgd, 16) >> 12,
    "tid": async_idx,
    "ph": "i",
    "s": "g",
    "cat": "brk",
    "name": func,
    "ts": float(X) * tsc_hz_to_us,
    "args": {
      "at": inst
    }
  }, indent = "  ")
  for slice_line in slice.splitlines():
    print("  " + slice_line)

if __name__ == "__main__":
  args = parse_args()

  curr_slice     = CurrentSlice()
  curr_pgd       = "0"
  curr_async_idx = 0
  curr_func      = ""
  curr_Y         = ""

  vmlinux_wide  = args.vmlinux_wide
  file_name     = args.log_file
  perfed_pgd    = args.pgd
  tsc_hz_to_ns  = 1e+9 / args.tsc_in_hz
  tsc_hz_to_us  = tsc_hz_to_ns  / 1e+3
  max_no_slices = args.no_slices

  with open(f"{file_name}", "r") as file:
    print("{")
    print("\"vmlinux_wide\": " + "\"" + str(vmlinux_wide) + "\",")
    print("\"logFile\": " + "\"" + os.path.abspath(file_name) + "\",")
    print("\"displayTimeUnit\": \"ns\",")
    print("\"traceEvents\": [")
    for file_line in file:
      if no_slices >= max_no_slices:
        break

      if " -> " in file_line:
        a = file_line.split()

        curr_Y = a[ 11 ]
        b      = a[ 12 ].split("/")
        if (len(b) > 1):
          curr_func = b[ -1 ]
        else:
          curr_func = b[ 0 ]
        curr_func = curr_func.strip().replace("#########", " ")
        if "No symbol matches" in curr_func:
          curr_func = "no_symbol_matches"

        if curr_slice.func != "" and curr_slice.func != curr_func:
          if curr_slice.mismatch:
            flush_slices((curr_slice.pgd, curr_async_idx), a[ 11 ])
            print_slice(curr_slice.pgd, curr_async_idx, int(curr_slice.line_idx), curr_slice.cat, curr_slice.func, curr_slice.X, a[ 11 ])
          else:
            print_slice(curr_slice.pgd, curr_async_idx, int(curr_slice.line_idx), curr_slice.cat, curr_slice.func, curr_slice.X, curr_slice.Y)
          curr_slice.set(curr_pgd, a[ 0 ], a[ 4 ], curr_func, a[ 11 ], a[ 11 ])

        if curr_slice.func == "":
          curr_slice.set(curr_pgd, a[ 0 ], a[ 4 ], curr_func, a[ 11 ], a[ 11 ])

        if curr_slice.func == curr_func:
          if curr_slice.pgd == curr_pgd:
            curr_slice.set(curr_slice.pgd, curr_slice.line_idx, curr_slice.cat, curr_slice.func, curr_slice.X, a[ 11 ])
          else:
            print_slice(curr_slice.pgd, curr_async_idx, int(curr_slice.line_idx), curr_slice.cat, curr_slice.func, curr_slice.X, curr_slice.Y)
            curr_slice.set(curr_pgd, a[ 0 ], a[ 4 ], curr_slice.func, a[ 11 ], a[ 11 ])

          if "RET" in a[ 5 ]:
            print_slice(curr_slice.pgd, curr_async_idx, int(curr_slice.line_idx), curr_slice.cat, curr_slice.func, curr_slice.X, curr_slice.Y)

            if len(slices[ (curr_pgd, curr_async_idx) ]) == 0:
              curr_slice.reset()
            else:
              slice = slices[ (curr_pgd, curr_async_idx) ].pop()
              curr_slice.set(slice.pgd, slice.line_idx, slice.cat, slice.func, slice.X, slice.Y, True)
          elif "CALL" in a[ 5 ]:
            slices[ (curr_pgd, curr_async_idx) ].append(Slice(curr_slice.pgd, curr_slice.line_idx, curr_slice.cat, curr_slice.func, curr_slice.X, curr_slice.Y))
            curr_slice.reset()
          else:
            curr_slice.mismatch = False
      else:
        # there cannot be two consecutive "Pid Enter" or "Pid Exit" lines
        if "Pid Enter" in file_line or "Pid Exit" in file_line:
          a = file_line.split()

          for slice_key in sorted(list(slices), key = lambda k: k[ 1 ], reverse = True):
            flush_slices(slice_key, a[ 4 ])
          if curr_slice.func != "":
            print_slice(curr_slice.pgd, curr_async_idx, int(curr_slice.line_idx), curr_slice.cat, curr_slice.func, curr_slice.X, a[ 4 ])
          curr_async_idx = 0

          curr_slice.reset()
          curr_pgd = "0" if "Pid Exit" in file_line else a[ 2 ]

        # these lines generates an "Async  Reset" line
        # these lines generates a "Pid Reset" line
        if "D :: " in file_line or "O :: " in file_line:
          if vmlinux_wide:
            curr_pgd = "0"

          a = file_line.split()

          for slice_key in sorted(list(slices), key = lambda k: k[ 1 ], reverse = True):
            flush_slices(slice_key, a[ 2 ])
          if curr_slice.func != "":
            print_slice(curr_slice.pgd, curr_async_idx, int(curr_slice.line_idx), curr_slice.cat, curr_slice.func, curr_slice.X, a[ 2 ])
          curr_async_idx = 0

          curr_slice.reset()

        if "PMU_0 :: " in file_line:
          a = file_line.split()

          print_pmu_event(curr_pgd, curr_async_idx, a[ 2 ], a[ 5 ], a[ 6 ], a[ 9 ], "pmu_cfg_" + a[ 11 ], curr_func)
        if "PMU_1 :: " in file_line:
          a = file_line.split()

          print_pmu_event(curr_pgd, curr_async_idx, a[ 2 ], a[ 5 ], a[ 6 ], a[ 9 ], "pmu_cfg_" + a[ 11 ], curr_func)
          #PDIST counters have accurate TSC. As such, we can update the "end" of the current slice.
          if curr_slice.func != "":
            #PDIST counters can hit on *RET* instructions. We update the current slice while still active.
            curr_slice.Y = a[ 2 ]

        if "BRK :: " in file_line:
          a = file_line.split()

          print_brk_event(curr_pgd, curr_async_idx, a[ 2 ], a[ 3 ], curr_func)

        if "Async Adjust" in file_line:
          continue
        elif "Async  Enter" in file_line:
          a = file_line.split()

          for slice_key in sorted(list(slices), key = lambda k: k[ 1 ], reverse = True):
            flush_slices(slice_key, a[ 5 ])
          if curr_slice.func != "":
            print_slice(curr_slice.pgd, curr_async_idx, int(curr_slice.line_idx), curr_slice.cat, curr_slice.func, curr_slice.X, a[ 5 ])
          curr_async_idx = curr_async_idx + 1

          curr_slice.reset()
        elif "Async   Exit" in file_line:
          a = file_line.split()

          if (len(slices[ (curr_pgd, curr_async_idx) ]) > 0):
            raise ValueError(f"Error: async_idx {curr_async_idx} has {len(slices[ (curr_pgd, curr_async_idx) ])} slices left")
          if curr_slice.func != "":
            print_slice(curr_slice.pgd, curr_async_idx, int(curr_slice.line_idx), curr_slice.cat, curr_slice.func, curr_slice.X, a[ 5 ])
          if curr_async_idx > 0:
            curr_async_idx = curr_async_idx - 1

          curr_slice.reset()
    print("]")
    print("}")
