
import os
import json
import argparse
import collections
import dataclasses

@dataclasses.dataclass
class Slice:
  id: str
  cat: str
  func: str
  X: str
  Y: str

no_slices = 0
slices    = collections.defaultdict(list)

curr_async_idx = 0
async_idx      = 0

def parse_args():
  parser = argparse.ArgumentParser(description="Generate Perfetto trace from log file")
  parser.add_argument("--log-file", type=str, help="Path to the log file")
  parser.add_argument("--tsc-in-hz", type=float, help="TSC frequency in Hz")
  parser.add_argument("--no-slices", type=int, help="Max no of slices")
  return parser.parse_args()

def flush_slices(async_level, Y_end, tsc_hz_to_us):
  global slices

  while len(slices[ async_level ]) >= 1:
    slice = slices[ async_level ].pop()
    print_slice(async_level, int(slice.id), slice.cat, slice.func, float(slice.X) * tsc_hz_to_us, float(Y_end) * tsc_hz_to_us)

def print_slice(async_level, id, cat, func, X, Y):
  global no_slices
  global async_idx

  if X != 0.0:
    slice = json.dumps({
      "pid": 8080,
      "tid": 8080 + async_level,
      "ph": "X",
      "id": id,
      "cat": cat,
      "name": func,
      "ts": X,
      "dur": Y - X,
    }, indent = "  ")
    for slice_line in slice.splitlines():
      print("  " + slice_line)
    no_slices += 1

if __name__ == "__main__":
  args = parse_args()

  id   = ""
  cat  = ""
  inst = ""
  func = ""
  X    = ""
  Y    = ""

  my_flag = False
  
  curr_func = ""
  curr_Y    = ""

  file_name     = args.log_file
  tsc_hz_to_ns  = 1e+9 / args.tsc_in_hz
  tsc_hz_to_us  = tsc_hz_to_ns  / 1e+3
  max_no_slices = args.no_slices

  no_mistmatches   = 0
  no_async_adjusts = 0
  no_async_resets  = 0

  with open(f"{file_name}", "r") as file:
    print("{")
    print("\"logFile\": " + "\"" + os.path.abspath(file_name) + "\",")
    print("\"displayTimeUnit\": \"ns\",")
    print("\"traceEvents\": [")
    for file_line in file:
      if no_slices >= max_no_slices:
        break

      if " -> " in file_line:
        a = file_line.split()
        b = a[ 12 ].split("/")
        if (len(b) > 1):
          curr_func = b[ -1 ]
        else:
          curr_func = b[ 0 ]
        curr_func = curr_func.strip().replace("#########", " ")
        if "No symbol matches" in curr_func:
          curr_func = "no_symbol_matches"
        curr_Y = a[ 11 ]

        if func != "" and func != curr_func:
          if my_flag:
            no_mistmatches = no_mistmatches + 1

            flush_slices(async_idx, curr_Y, tsc_hz_to_us)
            Y = curr_Y
          print_slice(curr_async_idx, int(id), cat, func, float(X) * tsc_hz_to_us, float(Y) * tsc_hz_to_us)

          id   = a[ 0 ]
          cat  = a[ 4 ]
          inst = a[ 5 ]
          func = curr_func
          X    = a[ 11 ]
          Y    = a[ 11 ]

          my_flag = False

        if func == "":
          id   = a[ 0 ]
          cat  = a[ 4 ]
          inst = a[ 5 ]
          func = curr_func
          X    = a[ 11 ]
          Y    = a[ 11 ]

          my_flag = False
        if func == curr_func:
          id   = id
          cat  = cat
          inst = a[ 5 ]
          func = func
          X    = X
          Y    = a[ 11 ]

          if "RET" in  inst:
            print_slice(async_idx, int(id), cat, func, float(X) * tsc_hz_to_us, float(Y) * tsc_hz_to_us)

            if len(slices[ async_idx ]) == 0:
              id   = ""
              cat  = ""
              inst = ""
              func = ""
              X    = ""
              Y    = ""

              my_flag = False
            else:
              slice = slices[ async_idx ].pop()

              id   = slice.id
              cat  = slice.cat
              inst = ""
              func = slice.func
              X    = slice.X
              Y    = slice.Y

              my_flag = True
          elif "CALL" in inst:
            slices[ async_idx ].append(Slice(id, cat, func, X, Y))

            id   = ""
            cat  = ""
            inst = ""
            func = ""
            X    = ""
            Y    = ""

            my_flag = False
          else:
            my_flag = False

        curr_async_idx = async_idx
      else:
        if "D :: " in file_line or "O :: " in file_line:
          a = file_line.split()
          curr_Y = a[ 2 ]

          for async_level in sorted(list(slices), reverse = True):
            flush_slices(async_level, curr_Y, tsc_hz_to_us)
          if func != "":
            print_slice(curr_async_idx, int(id), cat, func, float(X) * tsc_hz_to_us, float(curr_Y) * tsc_hz_to_us)
          async_idx = 0

          id   = ""
          cat  = ""
          inst = ""
          func = ""
          X    = ""
          Y    = ""

          my_flag = False
        elif "Async Adjust" in file_line:
          no_async_adjusts = no_async_adjusts + 1
        elif "Async  Enter" in file_line:
          async_idx = async_idx + 1
        elif "Async   Exit" in file_line:
          if (len(slices[ async_idx ]) > 0):
            raise ValueError(f"Error: async_idx {async_idx} has {len(slices[ async_idx ])} slices left")
          if async_idx > 0:
            async_idx = async_idx - 1
        elif "Async  Reset" in file_line:
          no_async_resets = no_async_resets + 1

          a = file_line.split()
          curr_Y = a[ 5 ]

          for async_level in sorted(list(slices), reverse = True):
            flush_slices(async_level, curr_Y, tsc_hz_to_us)
          if func != "":
            print_slice(curr_async_idx, int(id), cat, func, float(X) * tsc_hz_to_us, float(curr_Y) * tsc_hz_to_us)
          async_idx = 0

          id   = ""
          cat  = ""
          inst = ""
          func = ""
          X    = ""
          Y    = ""

          my_flag = False
        else:
          continue
    print("]")
    print("}")

  print(f"no_mistmatches: {no_mistmatches}")
  print(f"no_async_adjusts: {no_async_adjusts}")
  print(f"no_async_resets: {no_async_resets}")
