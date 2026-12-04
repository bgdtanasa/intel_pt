
import os
import json
import argparse

no_slices = 0

def parse_args():
  parser = argparse.ArgumentParser(description="Generate Perfetto trace from log file")
  parser.add_argument("--log-file", type=str, help="Path to the log file")
  parser.add_argument("--tsc-in-hz", type=float, help="TSC frequency in Hz")
  parser.add_argument("--no-slices", type=int, help="Max no of slices")
  return parser.parse_args()

def print_slice(id, ctx, func, X, Y, category):
  global no_slices

  if X != 0.0:
    slice = json.dumps({
      "id": id,
      "ctx": ctx,
      "name": func,
      "ph": "X",
      "ts": X,
      "dur": Y - X,
      "cat": category
    }, indent = "  ")
    for slice_line in slice.splitlines():
      print("  " + slice_line)
    no_slices += 1

if __name__ == "__main__":
  args = parse_args()

  id       = ""
  ctx      = ""
  func     = ""
  X        = ""
  Y        = ""
  category = ""

  file_name     = args.log_file
  tsc_hz_to_ns  = 1e+9 / args.tsc_in_hz
  tsc_hz_to_us  = tsc_hz_to_ns  / 1e+3
  max_no_slices = args.no_slices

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

        if func == "":
          id       = a[ 0 ]
          ctx      = a[ 1 ]
          func     = curr_func
          X        = a[ 11 ]
          Y        = a[ 11 ]
          category = a[ 4 ]
        if func == curr_func:
          id        = id
          ctx       = ctx
          func      = func
          X         = X
          Y         = a[ 11 ]
          category  = category
        else:
          print_slice(int(id), int(ctx), func, float(X) * tsc_hz_to_us, float(Y) * tsc_hz_to_us, category)

          id       = a[ 0 ]
          ctx      = a[ 1 ]
          func     = curr_func
          X        = a[ 11 ]
          Y        = a[ 11 ]
          category = a[ 4 ]
      else:
        if (X != "") and (Y != ""):
          print_slice(int(id), int(ctx), func, float(X) * tsc_hz_to_us, float(Y) * tsc_hz_to_us, category)

        id       = ""
        ctx      = ""
        func     = ""
        X        = ""
        Y        = ""
        category = ""
    print("]")
    print("}")
