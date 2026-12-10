#ifndef _PMU_
#define _PMU_

#include <sys/types.h>

#include <linux/types.h>
#include <linux/perf_event.h>

typedef struct {
  int                          fd;
  struct perf_event_mmap_page* pg;
  __u64                        config;
  unsigned int                 precise_ip;
} pmu_t;

extern void perfed_pmu(const pid_t perfed_pid,
                       const int   perfed_cpu,
                       const int   intel_pt_fd);

extern const pmu_t* get_pmu(const unsigned long long int pmu_idx);
extern void pmu_close(void);

#endif
