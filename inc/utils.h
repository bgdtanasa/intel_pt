#ifndef _UTILS_
#define _UTILS_

typedef enum {
  // normal running conditions
  PERFED_STATUS_RUNNING = 0,
  PERFED_STATUS_RUNNING_PTRACING,
  PERFED_STATUS_RUNNING_DECODING,
  // ending conditions
  PERFED_STATUS_ENDING_FULL_AUX_BUFFER = 100,
#if defined(EN_PTRACE_BRK)
  PERFED_STATUS_ENDING_FULL_BRK_BUFFER,
#endif
  // signals
  PERFED_STATUS_SIG_INT = 200,
  PERFED_STATUS_SIG_MAPPING_BUSY,
  PERFED_STATUS_SIG_MAPPING_MODIFIED,
  PERFED_STATUS_SIG_MAPPING_INVALID
} perfed_status_t;

extern volatile perfed_status_t perfed_status;

static inline __attribute__((always_inline)) unsigned long long int read_tsc(void) {
  unsigned int lo;
  unsigned int hi;

  asm volatile ("rdtsc" : "=a"(lo), "=d"(hi));
#if 0
  asm volatile ("mfence" : : : "memory");
#endif

  return (((unsigned long long int) (hi)) << 32llu) |
         (((unsigned long long int) (lo)) <<  0llu);
}

#endif
