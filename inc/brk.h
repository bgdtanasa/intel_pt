#ifndef _BRK_
#define _BRK_

#include "xed.h"
#if defined(EN_PTRACE_UNWIND)
#include "x_unwind.h"
#endif

#include <sys/user.h>

#if defined(EN_PTRACE_UNWIND)
#define BRK_QUEUE_LEN (UNWIND_QUEUE_LEN)
#else
#define BRK_QUEUE_LEN (8192u)
#endif

typedef enum {
  BRK_STATUS_THREAD_NOT_CREATED = 0,
  BRK_STATUS_THREAD_RUNNING,
  BRK_STATUS_THREAD_CLEANING,
  BRK_STATUS_THREAD_KILLED
} brk_status_t;

typedef struct {
  unsigned long long int  tsc;
  unsigned long long int  addr;
  struct user_regs_struct uregs;
#if defined(EN_PTRACE_UNWIND)
  unwind_insts_t*         unwind_insts;
#endif
} brk_info_t;

extern int                   brking_cpu;
extern volatile brk_status_t brk_status;

extern brk_info_t   brk_queue[ BRK_QUEUE_LEN ];
extern unsigned int brk_queue_head;
extern unsigned int brk_queue_tail;

extern void add_brk(const inst_t* const inst);
extern void perfed_brks(const int perfed_pid);
extern void brk_close(void);

#endif
