#ifndef _XED_
#define _XED_

#include "xed-types.h"
#include "xed-category-enum.h"
#include "xed-iclass-enum.h"
#include "xed-reg-enum.h"
#include "xed-operand-enum.h"
#include "xed-common-defs.h"
#include "xed-flags.h"

#if defined(EN_PTRACE_UNWIND)
#include "x_dwarf.h"
#endif

#if 1
#define PRINT_XED
#else
#if 0
#define PRINT_XED_BRANCHES_ONLY
#endif
#endif

#define COND_BRANCH          (1u << 0u)
#define UNCOND_DIRECT_BRANCH (1u << 1u)
#define INDIRECT_BRANCH      (1u << 2u)
#define FAR_TRANSFER         (1u << 3u)

#define MAX_NO_DWARF_UNWINDS (3000000llu)
#define MAX_NO_BINARIES      (512u)
#define MAX_BINARY_LENGTH    (256u)
#define MAX_NO_INSTS         (60000000llu)
#define MAX_NO_CTXS          (25u)

#define SW_UTIL_QUEUE_LEN (1u * 1024u)

#if defined(EN_PTRACE_UNWIND)
typedef enum {
  CFA_RULE_NONE,
  CFA_RULE_REG,
  CFA_RULE_EXP
} dwarf_cfa_rule_t;

typedef struct {
  dwarf_cfa_rule_t rule;
  struct {
    unsigned int reg;
    signed int   reg_offset;
    void*        exp;
  } s;
} dwarf_cfa_t;

typedef enum {
  REG_RULE_NONE,
  REG_RULE_CFA,
  REG_RULE_REG,
  REG_RULE_EXP,
  REG_RULE_UNDEFINED
} dwarf_reg_rule_t;

typedef struct {
  dwarf_reg_rule_t rule;
  union {
    signed int   cfa;
    unsigned int reg;
  } u;
  void* exp;
} dwarf_reg_t;

typedef struct {
  unsigned long long int base_addr;
  unsigned long long int addr;
  dwarf_cfa_t            cfa;
  dwarf_reg_t            regs[ MAX_NO_REGS ];
} dwarf_unwind_t;
#endif

typedef struct {
  unsigned long long int addr;
} ret_t;

typedef struct {
  unsigned long long int addr;
  ret_t                  ret_to;
} call_t;

typedef struct {
  unsigned long long int addr;
} jmp_t;

typedef struct {
  unsigned int type;
  union {
    call_t c;
    jmp_t  j;
    ret_t  r;
  } u;
} cofi_t;

typedef struct {
  const char*            binary;
  unsigned long long int base_addr;
  unsigned long long int addr;
  xed_category_enum_t    category;
  xed_iclass_enum_t      iclass;
  xed_uint_t             length;
  cofi_t                 cofi;
#if defined(EN_PTRACE_UNWIND)
  const dwarf_unwind_t*  dwarf_unwind;
#endif
} inst_t;

typedef struct {
#if defined(EN_RET_COMPRESSION)
  unsigned int en_ret_compression;
#endif

  const inst_t*          call;
  unsigned long long int t_call;
  const inst_t*          ret;

  double tsc_c;
  double tsc_r;

  unsigned long long int no_insts_c;
  unsigned long long int no_insts_r;
} call_stack_t;

typedef struct {
  unsigned long long int tsc;
  unsigned int           out;
  double                 util;
} sw_util_t;

#if defined(EN_PTRACE_UNWIND)
extern dwarf_unwind_t*    dwarf_unwinds;
extern unsigned long long no_dwarf_unwinds;
#endif
extern char               binaries[ MAX_NO_BINARIES ][ MAX_BINARY_LENGTH ];
extern unsigned int       no_binaries;
extern inst_t*            insts;
extern unsigned long long no_insts;

#if defined(EN_SW_UTIL)
extern sw_util_t    sw_util_queue[ SW_UTIL_QUEUE_LEN ];
extern unsigned int sw_util_queue_head;
extern unsigned int sw_util_queue_tail;
#endif

extern const char* parse_get_binary(const char* const xed_file, const unsigned int add_file);
#if defined(EN_PTRACE_UNWIND)
extern void        parse_dwarf(const char* const xed_file, const unsigned long long int base_addr);
#endif
extern void        parse_objdump(const int perfed_pid, const char* const xed_file, const unsigned long long int base_addr);
#if defined(EN_VMLINUX)
extern void        parse_vmlinux(void);
#endif

extern void perfed_xed(const int perfed_pid);

extern void xed_intel_pt_psb(const unsigned int           psb,
                             const double                 tsc,
                             const unsigned long long int cyc_cnt);
extern void xed_intel_pt_ovf(const double                 tsc,
                             const unsigned long long int cyc_cnt);
extern void xed_intel_pt_pip(const unsigned long long int pgd,
                             const double                 tsc,
                             const unsigned long long int cyc_cnt);
extern void xed_intel_pt_tsc(const double                 tsc,
                             const unsigned long long int cyc_cnt);
extern void xed_intel_pt_tip_enable(const unsigned long long int tip,
                                    const double                 tsc,
                                    const unsigned long long int cyc_cnt);
extern void xed_intel_pt_bip_fup(const unsigned long long int a,
                                 const unsigned long long int b,
                                 const double                 tsc,
                                 const unsigned long long int pmu_mask,
                                 const unsigned long long int mem_addr);
extern void xed_intel_pt_ptw_fup(const unsigned long long int ip,
                                 const double                 tsc,
                                 const unsigned long long int cyc_cnt,
                                 const unsigned long long int ptw);
extern void xed_intel_pt_tip_disable(const double                 tsc,
                                     const unsigned long long int cyc_cnt);

#if defined(EN_SW_UTIL)
extern void xed_tid_switch(const double tsc);
#endif

extern void xed_update_last_inst(const unsigned long long     addr,
                                 const double                 tsc,
                                 const unsigned long long int cyc_cnt);
extern void xed_process_branches(const unsigned int           tnt,
                                 const unsigned int           tnt_len,
                                 const unsigned long long int tip,
                                 const double                 tsc,
                                 const unsigned long long int cyc_cnt);

extern void xed_async_reset(const unsigned long long int tip,
                            const double                 tsc,
                            const unsigned long long int cyc_cnt,
                            const char* const            file,
                            const unsigned int           line);
extern void xed_async_enter(const unsigned long long int async_src,
                            const unsigned long long int async_dst,
                            const double                 tsc,
                            const unsigned long long int cyc_cnt);

extern void xed_tsc_err(const double tsc_err);

extern const inst_t*         xed_unwind_find_inst(const unsigned long long int addr);
#if defined(EN_PTRACE_UNWIND) && !defined(EN_PTRACE_BRK)
extern void                  xed_unwind(const double tsc);
#endif
#if defined(EN_PTRACE_UNWIND)
extern const dwarf_unwind_t* xed_unwind_find_dwarf(const unsigned long long int addr);
extern void                  xed_unwind_link_inst_to_dwarf(void);
#endif

#if defined(EN_PTRACE_BRK)
extern void xed_brk(const double tsc);
#endif

extern void xed_close(void);

extern unsigned int xed_is_enabled(const unsigned long long int addr,
                                   const double                 tsc,
                                   const unsigned long long int cyc_cnt);

#endif
