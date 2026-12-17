#include "pmu.h"

#include <stdio.h>
#include <errno.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>

#include <linux/perf_event.h>
#include <linux/hw_breakpoint.h>

#if !defined(PERF_ATTR_TYPE)
#error "PERF_ATTR_TYPE is not defined"
#endif
#if !defined(PERF_ATTR_CLOCK_ID)
#error "PERF_ATTR_CLOCK_ID is not defined"
#endif

#if 0
#define EN_FIX_PMU
#endif
#if 1
#define EN_GEN_PMU
#if 1
#define EN_GEN_PMU_PDIST_ONLY
#endif
#endif
#if !defined(EN_FIX_PMU) && !defined(EN_GEN_PMU)
#error "No PMUs have been selected"
#endif

#define GEN_PMU_CFG_1 (1)
#define GEN_PMU_CFG_2 (2)
#define GEN_PMU_CFG   (GEN_PMU_CFG_1)

#define PMU_PDIST_PERIOD     (128llu)
#define PMU_NON_PDIST_PERIOD (1llu)

// FIX_PMU_CFG
#define FIXED_PMU_INST_RETIRED_ANY ((__u64) (0x00C0llu))

// GEN_PMU_CFG_1
#define GEN_PMU_BR_INST_RETIRED_ALL_BRANCHES       ((__u64) (0x00C4llu))
#define GEN_PMU_BR_INST_RETIRED_ALL_FAR_BRANCHES   ((__u64) (0xBFC4llu))
#define GEN_PMU_BR_INST_RETIRED_NEAR_RETURN        ((__u64) (0xF7C4llu))
#define GEN_PMU_BR_INST_RETIRED_NEAR_CALL          ((__u64) (0xF9C4llu))
#define GEN_PMU_BR_INST_RETIRED_NEAR_INDIRECT_CALL ((__u64) (0xFBC4llu))
#define GEN_PMU_BR_INST_RETIRED_NEAR_REL_CALL      ((__u64) (0xFDC4llu))

// GEN_PMU_CFG_2
#define GEN_PMU_MEM_LOAD_UOPS_RETIRED_L1_HIT   ((__u64) (0x01D1llu))
#define GEN_PMU_MEM_LOAD_UOPS_RETIRED_L1_MISS  ((__u64) (0x08D1llu))
#define GEN_PMU_MEM_LOAD_UOPS_RETIRED_L2_HIT   ((__u64) (0x02D1llu))
#define GEN_PMU_MEM_LOAD_UOPS_RETIRED_L2_MISS  ((__u64) (0x10D1llu))
#define GEN_PMU_MEM_LOAD_UOPS_RETIRED_L3_HIT   ((__u64) (0x04D1llu))
#define GEN_PMU_MEM_LOAD_UOPS_RETIRED_DRAM_HIT ((__u64) (0x80D1llu))

static pmu_t pmus[ 64u ];

static void update_pmu(const int fd, struct perf_event_mmap_page* const pg, const __u64 config, const unsigned int precise_ip) {
  static unsigned int no_fix = 0u;
  static unsigned int no_gen = 0u;

  if (config == FIXED_PMU_INST_RETIRED_ANY) {
    pmus[ 32u + no_fix ] = (pmu_t) {
      .fd         = fd,
      .pg         = pg,
      .config     = config,
      .precise_ip = precise_ip
    };
    no_fix++;
  } else {
    pmus[  0u + no_gen ] = (pmu_t) {
      .fd         = fd,
      .pg         = pg,
      .config     = config,
      .precise_ip = precise_ip
    };
    no_gen++;
  }
}

static struct perf_event_mmap_page* mmap_pmu(const int pmu_fd) {
  void* const pmu_mem = mmap(NULL,
                             ((size_t) (4096llu)),
                             PROT_READ | PROT_WRITE,
                             MAP_SHARED,
                             pmu_fd,
                             0);
  if (pmu_mem != MAP_FAILED) {
    return ((struct perf_event_mmap_page* ) (pmu_mem));
  } else {
    fprintf(stderr, "mmap failed %s\n", strerror(errno));
  }

  return NULL;
}

static int install_pmu(const __u64        config,
                       const unsigned int precise_ip,
                       const pid_t        perfed_pid,
                       const int          perfed_cpu,
                       const int          intel_pt_fd) {
  int                    pmu_fd;
  struct perf_event_attr perf_attrs;

  memset(&perf_attrs, 0, sizeof(perf_attrs));
  perf_attrs.type           = ((__u32) (PERF_ATTR_TYPE));
  perf_attrs.size           = sizeof(struct perf_event_attr);
  perf_attrs.config         = config;
  perf_attrs.sample_period  = (precise_ip == 1u) ? (32llu * (PMU_PDIST_PERIOD)) : (128llu * (PMU_NON_PDIST_PERIOD));
  perf_attrs.sample_type    = PERF_SAMPLE_IP        |
                              PERF_SAMPLE_TID       |
                              PERF_SAMPLE_TIME      |
                              PERF_SAMPLE_CPU       |
                              PERF_SAMPLE_DATA_SRC;
  perf_attrs.read_format    = PERF_FORMAT_ID;
  perf_attrs.disabled       = 1;
#if defined(EN_VMLINUX)
  perf_attrs.exclude_kernel = 0;
#else
  perf_attrs.exclude_kernel = 1;
#endif
  //perf_attrs.exclude_hv     = 1;
  //perf_attrs.exclude_idle   = 1;
  perf_attrs.precise_ip     = (precise_ip == 1u) ? (3u) : (2u);
  perf_attrs.sample_id_all  = 1;
  //perf_attrs.exclude_host   = 1;
  //perf_attrs.exclude_guest  = 1;
  perf_attrs.use_clockid    = 1;
  perf_attrs.aux_output     = 1;
  perf_attrs.clockid        = ((__s32) (PERF_ATTR_CLOCK_ID));

  pmu_fd = syscall(SYS_perf_event_open,
                   &perf_attrs,
#if defined(EN_VMLINUX) && defined(EN_VMLINUX_WIDE)
#warning "Enabling PMU events in WIDE mode may generate useless information \
          This is because we only load the instructions of perfed_pid \
          PMU events outside of perfed_pid may be useless information"
                   -1,
#else
                   perfed_pid,
#endif
                   perfed_cpu,
                   intel_pt_fd,
                   PERF_FLAG_FD_CLOEXEC);
  if (pmu_fd != -1) {
    struct perf_event_mmap_page* const pmu_mem = mmap_pmu(pmu_fd);

    if (pmu_mem != NULL) {
      ioctl(pmu_fd, PERF_EVENT_IOC_RESET, 0);
      ioctl(pmu_fd, PERF_EVENT_IOC_ENABLE, 0);

      update_pmu(pmu_fd, pmu_mem, config, precise_ip);
      fprintf(stdout,
              "\t[%8d %3d] :: %04llX %08x :: %u\n",
              perfed_pid,
              perfed_cpu,
              config,
              ((unsigned int) (pmu_mem->index)),
              precise_ip);
    } else {
      update_pmu(-1, NULL, config, precise_ip);
      fprintf(stderr, "mmap_pmu failed %s\n", strerror(errno)); for (;;) {}
    }
  } else {
    fprintf(stdout, "perf_event_open[ %04llX ] failed :: %d %s\n", config, errno, strerror(errno));
  }

  return pmu_fd;
}

void perfed_pmu(const pid_t perfed_pid, const int perfed_cpu, const int intel_pt_fd) {
  int cnt_fd;

  fprintf(stdout, "====== PMU ======\n");
  // Fixed counters
#if defined(EN_FIX_PMU)
  // Fixed PDIST counters
  cnt_fd = install_pmu(FIXED_PMU_INST_RETIRED_ANY,                 1u, perfed_pid, perfed_cpu, intel_pt_fd);
  // Fixed non-PDIST counters
  // ...
#endif

  // General counters
#if defined(EN_GEN_PMU)
#if (GEN_PMU_CFG == GEN_PMU_CFG_1)
  #warning "GEN_PMU_CFG_1 has been selected"
  // General PDIST counters
  cnt_fd = install_pmu(GEN_PMU_BR_INST_RETIRED_ALL_BRANCHES,       1u, perfed_pid, perfed_cpu, intel_pt_fd);

  // General non-PDIST counters
#if !defined(EN_GEN_PMU_PDIST_ONLY)
  cnt_fd = install_pmu(GEN_PMU_BR_INST_RETIRED_ALL_FAR_BRANCHES,   0u, perfed_pid, perfed_cpu, intel_pt_fd);
  cnt_fd = install_pmu(GEN_PMU_BR_INST_RETIRED_NEAR_RETURN,        0u, perfed_pid, perfed_cpu, intel_pt_fd);
  cnt_fd = install_pmu(GEN_PMU_BR_INST_RETIRED_NEAR_CALL,          0u, perfed_pid, perfed_cpu, intel_pt_fd);
  cnt_fd = install_pmu(GEN_PMU_BR_INST_RETIRED_NEAR_INDIRECT_CALL, 0u, perfed_pid, perfed_cpu, intel_pt_fd);
  cnt_fd = install_pmu(GEN_PMU_BR_INST_RETIRED_NEAR_REL_CALL,      0u, perfed_pid, perfed_cpu, intel_pt_fd);
#endif
#elif (GEN_PMU_CFG == GEN_PMU_CFG_2)
  #warning "GEN_PMU_CFG_2 has been selected"
  // General PDIST counters
  cnt_fd = install_pmu(GEN_PMU_MEM_LOAD_UOPS_RETIRED_L1_MISS,      1u, perfed_pid, perfed_cpu, intel_pt_fd);

  // General non-PDIST counters
#if !defined(EN_GEN_PMU_PDIST_ONLY)
  cnt_fd = install_pmu(GEN_PMU_MEM_LOAD_UOPS_RETIRED_L1_HIT,       0u, perfed_pid, perfed_cpu, intel_pt_fd);
  cnt_fd = install_pmu(GEN_PMU_MEM_LOAD_UOPS_RETIRED_L2_MISS,      0u, perfed_pid, perfed_cpu, intel_pt_fd);
  cnt_fd = install_pmu(GEN_PMU_MEM_LOAD_UOPS_RETIRED_L2_HIT,       0u, perfed_pid, perfed_cpu, intel_pt_fd);
  cnt_fd = install_pmu(GEN_PMU_MEM_LOAD_UOPS_RETIRED_DRAM_HIT,     0u, perfed_pid, perfed_cpu, intel_pt_fd);
  cnt_fd = install_pmu(GEN_PMU_MEM_LOAD_UOPS_RETIRED_L3_HIT,       0u, perfed_pid, perfed_cpu, intel_pt_fd);
#endif
#else
#error "Invalid PMU_CFG"
#endif
#endif
  fprintf(stdout, "====== PMU ======\n");

  (void) (cnt_fd);
}

const pmu_t* get_pmu(const unsigned long long int pmu_idx) {
  return &pmus[ pmu_idx ];
}

void pmu_close(void) {
  for (unsigned long long int i = 0llu; i < 64llu; i++) {
    if (pmus[ i ].pg != NULL) {
      ioctl(pmus[ i ].fd, PERF_EVENT_IOC_DISABLE, 0);
      munmap(pmus[ i ].pg, ((size_t) (4096llu)));
      close(pmus[ i ].fd);
    }
  }
  memset(&pmus[ 0u ], 0, sizeof(pmus));
}
