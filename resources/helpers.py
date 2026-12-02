import gdb

def do_addr(idx, base_addr, addr, binary):
  block = gdb.block_for_pc(addr)
  sym   = gdb.execute(f"info symbol {addr:#x}", to_string = True)
  line  = gdb.find_pc_line(addr)
  if hasattr(line.symtab, 'filename'):
    a   = str(line.symtab.filename) + ":" + str(line.line);
  else:
    a   = str("unknown") + ":" + str(line.line);

  sym = sym.strip().split("in section")
  if "+" in sym[ 0 ]:
    sym = sym[ 0 ].split("+")
  sym = sym[ 0 ].strip().replace(" ", "#########")

  func_a = None
  func_b = None
  while block is not None and not(block.is_global or block.is_static):
    if block.function is not None:
      if func_a is None:
        func_a = str(block.function).strip().replace(" ", "#########")
      if func_b is None:
        func_b = str(block.function).strip().replace(" ", "#########")
      else:
        func_b = func_b + "/" + str(block.function).strip().replace(" ", "#########")
    block = block.superblock

  if func_a is None and func_b is None:
    block = gdb.block_for_pc(addr)
    while block is not None and block.function is None:
      block = block.superblock
    if block is not None and block.function is not None:
      func_a = str(block.function).strip().replace(" ", "#########")
      func_b = str(block.function).strip().replace(" ", "#########")

  if block is not None:
    print(f"{idx:>10} :: {hex(base_addr):>12} {hex(addr):>32} {func_a:>48} {func_b:>48} {binary} {a}")
  else:
    if "No symbol matches" in sym:
      print(f"{idx:>10} :: {hex(base_addr):>12} {hex(addr):>32} {str("__UNK_BLK__"):>48} {str("__UNK_SYM__"):>48} {binary} {a}")
    else:
      print(f"{idx:>10} :: {hex(base_addr):>12} {hex(addr):>32} {str("__UNK_BLK__"):>48} {sym:>48} {binary} {a}")

