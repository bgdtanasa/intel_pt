#include <emmintrin.h>
#include <immintrin.h>

#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sched.h>
#include <pthread.h>
#include <cpuid.h>
#include <fcntl.h>
#include <signal.h>

#include <sys/stat.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/ptrace.h>
#include <sys/wait.h>
#include <sys/user.h>

#include <linux/hw_breakpoint.h>
#include <linux/perf_event.h>

#include "utils.h"
#include "intel_pt.h"
#include "xed.h"
#include "proc.h"
#if defined(EN_PMU)
#include "pmu.h"
#endif
#include "kmod.h"
#if defined(EN_PTRACE_UNWIND)
#include "x_unwind.h"
#endif
#if defined(EN_PTRACE_BRK)
#include "brk.h"
#endif

#if 0
#define PRINT_RECORD
#endif

#ifndef TASK_COMM_LEN
#define TASK_COMM_LEN (128u)
#endif

#if !defined(PERF_ATTR_CLOCK_ID)
#error "PERF_ATTR_CLOCK_ID is not defined"
#endif

// /sys/bus/event_source/devices/intel_pt/type
#if !defined(INTEL_PT_TYPE)
#error "INTEL_PT_TYPE is not defined"
#endif
// /sys/bus/event_source/devices/intel_pt/format/*
#define INTEL_PT_CONFIG_PT         ((__u64) (1llu <<  0llu))
#define INTEL_PT_CONFIG_CYC        ((__u64) (1llu <<  1llu))
#define INTEL_PT_CONFIG_PWR_EVT    ((__u64) (1llu <<  4llu))
#define INTEL_PT_CONFIG_FUP_ON_PTW ((__u64) (1llu <<  5llu))
#if defined(EN_MTC)
#define INTEL_PT_CONFIG_MTC        ((__u64) (1llu <<  9llu))
#else
#define INTEL_PT_CONFIG_MTC        ((__u64) (0llu <<  9llu))
#endif
#define INTEL_PT_CONFIG_TSC        ((__u64) (1llu << 10llu))
#if defined(EN_RET_COMPRESSION)
#define INTEL_PT_CONFIG_NORETCOMP  ((__u64) (0llu << 11llu))
#else
#define INTEL_PT_CONFIG_NORETCOMP  ((__u64) (1llu << 11llu))
#endif
#define INTEL_PT_CONFIG_PTW        ((__u64) (1llu << 12llu))
#define INTEL_PT_CONFIG_BRANCH     ((__u64) (1llu << 13llu))
#define INTEL_PT_CONFIG_MTC_PERIOD ((__u64) (0llu << 14llu))
#define INTEL_PT_CONFIG_CYC_THRESH ((__u64) (0llu << 19llu))
#define INTEL_PT_CONFIG_PSB_PERIOD ((__u64) (0llu << 24llu))
#define INTEL_PT_CONFIG_NOTNT      ((__u64) (0llu << 55llu))
#define INTEL_PT_CONFIG            ((INTEL_PT_CONFIG_PT)         | \
                                    (INTEL_PT_CONFIG_CYC)        | \
                                    (INTEL_PT_CONFIG_FUP_ON_PTW) | \
                                    (INTEL_PT_CONFIG_MTC)        | \
                                    (INTEL_PT_CONFIG_TSC)        | \
                                    (INTEL_PT_CONFIG_NORETCOMP)  | \
                                    (INTEL_PT_CONFIG_PTW)        | \
                                    (INTEL_PT_CONFIG_BRANCH)     | \
                                    (INTEL_PT_CONFIG_MTC_PERIOD) | \
                                    (INTEL_PT_CONFIG_CYC_THRESH) | \
                                    (INTEL_PT_CONFIG_PSB_PERIOD) | \
                                    (INTEL_PT_CONFIG_NOTNT))

#define ONE_KB   (1024llu)
#define ONE_MB   ((ONE_KB) * (ONE_KB))
#define N_KB(n)  ((n) * (ONE_KB))
#define N_MB(n)  ((n) * (ONE_MB))
#define ONE_PAGE (N_KB(4llu))

#define MMAP_DATA_NO_PAGES (12llu)
#define MMAP_SIZE          ((1llu + (1llu << (MMAP_DATA_NO_PAGES))) * (ONE_PAGE))
#define MMAP_AUX_NO_PAGES  (10llu)
#define MMAP_AUX_SIZE      ((1llu << (MMAP_AUX_NO_PAGES)) * (ONE_PAGE))

#define DATA_BUFFER_SIZE (N_MB(2llu))
#define AUX_BUFFER_SIZE  (N_MB(8llu))

#define AUX_MEMCPY_SSE  (0u)
#define AUX_MEMCPY_AVX  (1u)
#define AUX_MEMCPY      (AUX_MEMCPY_AVX)
#if (AUX_MEMCPY == AUX_MEMCPY_SSE)
#define AUX_ALIGNMENT   ((unsigned long long int) (sizeof(__m128i)))
#elif (AUX_MEMCPY == AUX_MEMCPY_AVX)
#define AUX_ALIGNMENT   ((unsigned long long int) (sizeof(__m256i)))
#else
#endif

#define IA32_TSC_ADJUST               (0x003Bllu)
#define IA32_PERFEVTSEL0              (0x0186llu)
#define IA32_PERFEVTSEL1              (0x0187llu)
#define IA32_PERFEVTSEL2              (0x0188llu)
#define IA32_PERFEVTSEL3              (0x0189llu)
#define IA32_FIXED_CTR0               (0x0309llu)
#define IA32_FIXED_CTR1               (0x030Allu)
#define IA32_FIXED_CTR2               (0x030Bllu)
#define IA32_PERF_CAPABILITIES        (0x0345llu)
#define IA32_FIXED_CTR_CTRL           (0x038Dllu)
#define IA32_PERF_GLOBAL_STATUS       (0x038Ellu)
#define IA32_PERF_GLOBAL_CTRL         (0x038Fllu)
#define IA32_PERF_GLOBAL_STATUS_RESET (0x0390llu)
#define IA32_PERF_GLOBAL_STATUS_SET   (0x0391llu)
#define IA32_PERF_GLOBAL_INUSE        (0x0392llu)
#define IA32_PEBS_ENABLE              (0x03F1llu)
#define IA32_RTIT_CTL                 (0x0570llu)
#define IA32_RTIT_STATUS              (0x0571llu)

#define MSR_RELOAD_FIXED_CTR0 (0x1309llu)
#define MSR_RELOAD_FIXED_CTR1 (0x130Allu)
#define MSR_RELOAD_FIXED_CTR2 (0x130Bllu)

#define MSR_RELOAD_PMC0 (0x14C1llu)
#define MSR_RELOAD_PMC1 (0x14C2llu)
#define MSR_RELOAD_PMC2 (0x14C3llu)
#define MSR_RELOAD_PMC3 (0x14C4llu)

typedef struct {
  __u32 pid;
  __u32 tid;
  __u64 time;
  __u32 cpu;
  __u32 res;
} sample_id_t;

typedef struct {
  __u64       id;
  __u64       lost;
  sample_id_t sample_id;
} perf_record_lost_t;

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
typedef struct {
  __u32 pid;
  __u32 tid;
  __u64 addr;
  __u64 len;
  __u64 pgoff;
  union {
    struct {
      __u32 maj;
      __u32 min;
      __u64 ino;
      __u64 ino_generation;
    } s_1;
    struct {
      __u8  build_id_size;
      __u8  __reserved_1;
      __u16 __reserved_2;
      __u8  build[ 20u ];
    } s_2;
  } u;
  __u32       prot;
  __u32       flags;
  char        filename[ 0u ];
  sample_id_t id;
} perf_record_mmap2_t;
#pragma GCC diagnostic pop

typedef struct {
  __u64       aux_offset;
  __u64       aux_size;
  __u64       flags;
  sample_id_t id;
} perf_record_aux_t;

typedef struct {
  __u32 pid;
  __u32 tid;
} perf_record_itrace_start_t;

typedef struct {
  __u64       lost;
  sample_id_t id;
} perf_record_lost_samples_t;

typedef struct {
  sample_id_t id;
} perf_record_switch_t;

typedef struct {
  __u32       next_prev_pid;
  __u32       next_prev_tid;
  sample_id_t id;
} perf_record_switch_wide_t;

typedef union {
  perf_record_lost_t         record_lost;
  perf_record_mmap2_t        record_mmap2;
  perf_record_aux_t          record_aux;
  perf_record_itrace_start_t record_itrace_start;
  perf_record_lost_samples_t record_lost_samples;
  perf_record_switch_t       record_switch;
  perf_record_switch_wide_t  record_switch_wide;
} perf_record_t;

volatile perfed_status_t perfed_status = PERFED_STATUS_RUNNING;

char         perfed_name[ TASK_COMM_LEN ];
static pid_t perfed_pid;
static int   perfed_cpu;
static int   perfed_msr_fd;
static int   perfing_cpu;
static int   perfing_fd;

static struct perf_event_mmap_page* perf_metadata;
static __u8*                        perf_data_buffer;
static __u8*                        perf_aux_buffer;
static struct perf_event_header     perf_header __attribute__((aligned(64)));
static __u8*                        data_header = ((__u8*) (&perf_header));
static __u8*                        data_buffer;
static __u8*                        aux_buffer;
static perf_record_t*               perf_record;

unsigned long long int tsc_adj;
unsigned long long int tsc_hz;
double                 tsc_hz_ns;
unsigned long long int tsc_ratio;
unsigned long long int base_hz;
unsigned long long int bus_hz;

#if defined(EN_SW_UTIL)
static __u64 switch_ref;
static __u64 switch_in;
static __u64 switch_out;
static __u64 last_switch_in;
static __u64 last_switch_out;
#endif

static void perfed_msr(void) {
  char fd_name[ 128u ];

  sprintf(&fd_name[ 0u ], "/dev/cpu/%d/msr", perfed_cpu);
  perfed_msr_fd = open(&fd_name[ 0u ], O_RDWR);
  if (perfed_msr_fd != -1) {
    unsigned long long int msr_val;

    fprintf(stdout, "====== MSR ======\n");
    if (pread(perfed_msr_fd, &msr_val, sizeof(msr_val), IA32_TSC_ADJUST) == sizeof(msr_val)) {
      fprintf(stdout, "IA32_TSC_ADJUST = %016llx\n", msr_val);

      tsc_adj = msr_val;
    }
    if (pread(perfed_msr_fd, &msr_val, sizeof(msr_val), IA32_RTIT_CTL) == sizeof(msr_val)) {
      fprintf(stdout, "IA32_RTIT_CTL   = %016llx\n", msr_val);
      fprintf(stdout, "\tTraceEn   = %16llx\n", (msr_val >>  0llu) & 0x01llu);
      fprintf(stdout, "\tCYCEn     = %16llx\n", (msr_val >>  1llu) & 0x01llu);
      fprintf(stdout, "\tOS        = %16llx\n", (msr_val >>  2llu) & 0x01llu);
      fprintf(stdout, "\tUser      = %16llx\n", (msr_val >>  3llu) & 0x01llu);
      fprintf(stdout, "\tCR3Filter = %16llx\n", (msr_val >>  7llu) & 0x01llu);
      fprintf(stdout, "\tToPA      = %16llx\n", (msr_val >>  8llu) & 0x01llu);
      fprintf(stdout, "\tMTCEn     = %16llx\n", (msr_val >>  9llu) & 0x01llu);
      fprintf(stdout, "\tTSCEn     = %16llx\n", (msr_val >> 10llu) & 0x01llu);
      fprintf(stdout, "\tDisRETC   = %16llx\n", (msr_val >> 11llu) & 0x01llu);
      fprintf(stdout, "\tBranchEn  = %16llx\n", (msr_val >> 13llu) & 0x01llu);
      fprintf(stdout, "\tMTCFreq   = %16llx\n", (msr_val >> 14llu) & 0x0Fllu);
      fprintf(stdout, "\tCycThresh = %16llx\n", (msr_val >> 19llu) & 0x0Fllu);
      fprintf(stdout, "\tPSBFreq   = %16llx\n", (msr_val >> 24llu) & 0x0Fllu);
      fprintf(stdout, "\tEventEn   = %16llx\n", (msr_val >> 31llu) & 0x0Fllu);
      fprintf(stdout, "\tInjectPsb = %16llx\n", (msr_val >> 56llu) & 0x01llu);
    }
    fprintf(stdout, "====== MSR ======\n");

    close(perfed_msr_fd);
  } else {
    fprintf(stderr, "open failed %s\n", strerror(errno));
  }
}

static void* perfing_main(void* args __attribute__((unused))) {
  // The perfing thread blocks all signals, so they are delivered to the main thread.
  {
    sigset_t sigset;

    sigfillset(&sigset);
    // These signals are allowed in order to catch possible errors within this thread.
    sigdelset(&sigset, SIGSEGV);
    sigdelset(&sigset, SIGBUS);
    sigdelset(&sigset, SIGFPE);
    sigdelset(&sigset, SIGILL);
    // All the remaining signals go to the main thread.
    pthread_sigmask(SIG_BLOCK, &sigset, NULL);
    pthread_setname_np(pthread_self(), "perfing_main");
  }

  int       ret;
  cpu_set_t cpu_set;

  CPU_ZERO(&cpu_set);
  CPU_SET(perfing_cpu, &cpu_set);

  ret = pthread_setaffinity_np(pthread_self(), sizeof(cpu_set), &cpu_set);
  if (ret == 0) {
    unsigned int no_record_lost   = 0u;
    unsigned int no_record_aux    = 0u;
#if defined(EN_SW_UTIL)
    unsigned int no_record_switch = 0u;
#endif

    unsigned long long int sz_record_aux = 0llu;

    double aux_util     = 0.0;
    double aux_util_max = 0.0;

#if defined(EN_SW_UTIL)
    double      switch_util = 0.0;
    sample_id_t switch_id   = { 0 };
#endif

    const __u64 data_size      = perf_metadata->data_size;
    __u64       data_tail      = __atomic_load_n(&perf_metadata->data_tail, __ATOMIC_ACQUIRE);
    __u64       data_head;
    const __u64 aux_size       = perf_metadata->aux_size;
    const __u64 perf_header_sz = ((__u64) (sizeof(struct perf_event_header)));
    __u64       perf_record_sz = 0llu;

    int status;
#if defined(EN_PTRACE_UNWIND) && !defined(EN_PTRACE_BRK)
    unsigned long long int  perfed_ptrace_tsc;
    unsigned long long int  perfed_attach_tsc;
    unsigned long long int  perfed_detach_tsc;
    struct user_regs_struct perfed_uregs;
#endif

    fprintf(stdout,
            "perfing from cpu %2d via fd %2d on pid %6d at cpu %2d\n",
            perfing_cpu,
            perfing_fd,
            perfed_pid,
            perfed_cpu);

    (void) posix_memalign(((void**) (&data_buffer)), AUX_ALIGNMENT, DATA_BUFFER_SIZE * sizeof(__u8)); memset(data_buffer, 0x00, DATA_BUFFER_SIZE * sizeof(__u8));
    (void) posix_memalign(((void**) (&aux_buffer)),  AUX_ALIGNMENT, AUX_BUFFER_SIZE * sizeof(__u8));  memset(aux_buffer,  0x00, AUX_BUFFER_SIZE * sizeof(__u8));
    perf_record = ((perf_record_t*) (data_buffer));

    // Load the kernel module by stopping the perfed pid
    if (ptrace(PTRACE_ATTACH, perfed_pid, NULL, NULL) != -1l) {
waitpid_again_1:
      const pid_t perfed_pid_wait = waitpid(perfed_pid, &status, 0);

      if (perfed_pid_wait == perfed_pid) {
        if (WIFSTOPPED(status)) {
          const int sig = WSTOPSIG(status);

          if (sig == SIGSTOP) {
            perfed_kmod(perfed_pid);
            if (ptrace(PTRACE_DETACH, perfed_pid, NULL, NULL) == -1l) {
              fprintf(stderr, "PTRACE_DETACH failed %s\n", strerror(errno)); for (;;) {}
            }
          } else {
            if (ptrace(PTRACE_CONT, perfed_pid, NULL, sig) == -1l) {
              fprintf(stderr, "PTRACE_CONT failed %s\n", strerror(errno)); for (;;) {}
            }
            goto waitpid_again_1;
          }
        } else {
          fprintf(stderr, "WIFSTOPPED failed\n"); for (;;) {}
        }
      } else {
        fprintf(stderr, "waitpid failed :: %d vs %d\n", perfed_pid, perfed_pid_wait); for (;;) {}
      }
    } else {
      fprintf(stderr, "PTRACE_ATTACH failed %s\n", strerror(errno)); for (;;) {}
    }
    perfed_xed(perfed_pid);
    perfed_proc(perfed_pid, NULL);
#if defined(EN_PMU)
    perfed_pmu(perfed_pid, perfed_cpu, perfing_fd);
#endif
#if defined(EN_PTRACE_UNWIND)
    perfed_unwind(perfed_pid);
#endif
#if defined(EN_PTRACE_BRK)
    perfed_brks(perfed_pid);
#endif

    intel_pt_enable(perfing_fd); fprintf(stdout, "Enabling Intel PT at %20.2lf ...\n", ((double) (read_tsc())));
    for (;;) {
      data_head = __atomic_load_n(&perf_metadata->data_head, __ATOMIC_ACQUIRE);
      if (data_tail + perf_header_sz <= data_head) {
        // Replace this loop with non-temporal stores
        for (__u64 i = 0llu; i < perf_header_sz; i++) {
          data_header[ i ] = perf_data_buffer[ (i + data_tail) % data_size ];
        }
        data_tail      += perf_header_sz;
        perf_record_sz  = ((__u64) (perf_header.size)) - perf_header_sz;

        if (data_tail + perf_record_sz <= data_head) {
          // Replace this loop with non-temporal stores
          for (__u64 i = 0llu; i < perf_record_sz; i++) {
            data_buffer[ i ] = perf_data_buffer[ (i + data_tail) % data_size ];
          }
          data_tail += perf_record_sz;
          __atomic_store_n(&perf_metadata->data_tail, data_tail, __ATOMIC_RELEASE);

          switch (perf_header.type) {
            case PERF_RECORD_LOST: {
              if (perf_record->record_lost.sample_id.tid != ((__u32) (perfed_pid))) {
                break;
              }

              no_record_lost++;
              fprintf(stdout,
                      "    RECORD_LOST :: %20llu %12llu %12llu :: %6u\n",
                      perf_record->record_lost.sample_id.time,
                      perf_record->record_lost.id,
                      perf_record->record_lost.lost,
                      no_record_lost);
            } break;

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wzero-length-bounds"
#pragma GCC diagnostic ignored "-Wstringop-overread"
            case PERF_RECORD_MMAP2: {
              if (perf_record->record_mmap2.tid != ((__u32) (perfed_pid))) {
                break;
              }

              fprintf(stdout,
                      "     RECORD_MMAP2 :: %16llx - %16llx %c%c%c%c %s\n",
                      perf_record->record_mmap2.addr,
                      perf_record->record_mmap2.addr + perf_record->record_mmap2.len,
                      (perf_record->record_mmap2.prot & PROT_READ)   ? ('r') : ('-'),
                      (perf_record->record_mmap2.prot & PROT_WRITE)  ? ('w') : ('-'),
                      (perf_record->record_mmap2.prot & PROT_EXEC)   ? ('x') : ('-'),
                      (perf_record->record_mmap2.flags & MAP_SHARED) ? ('s') : ('p'),
                      &perf_record->record_mmap2.filename[ 0u ]);

              if (perf_record->record_mmap2.prot & PROT_EXEC) {
                fprintf(stdout, "New executable mapping\n");
              } else if ((perf_record->record_mmap2.prot & PROT_READ) && (perf_record->record_mmap2.prot & PROT_WRITE) && (perf_record->record_mmap2.flags & MAP_PRIVATE)) {
                if (strstr(&perf_record->record_mmap2.filename[ 0u ], "anon") != NULL) {
                  fprintf(stdout, "New possible stack\n");
                } else if (strstr(&perf_record->record_mmap2.filename[ 0u ], "heap") != NULL) {
                  // Check if the increasing of the heap changed the executable mappings
                }
              }
            } break;
#pragma GCC diagnostic pop

            case PERF_RECORD_AUX: {
              const __u64 aux_head      = __atomic_load_n(&perf_metadata->aux_head, __ATOMIC_ACQUIRE);
              const __u64 aux_tail      = __atomic_load_n(&perf_metadata->aux_tail, __ATOMIC_ACQUIRE);
              const __u64 rc_aux_offset = perf_record->record_aux.aux_offset;
              const __u64 rc_aux_size   = perf_record->record_aux.aux_size;

              // Some sanity checks
              if (aux_util > 1.0) {
                fprintf(stderr,
                        "PERF_RECORD_AUX util error :: %12llu %12llu\n",
                        aux_head - aux_tail,
                        aux_size); for (;;) {}
              }
              if (rc_aux_offset != aux_tail) {
                fprintf(stderr,
                        "PERF_RECORD_AUX tail error :: %12llu %12llu\n",
                        rc_aux_offset, aux_tail); for (;;) {}
              }

              aux_util = ((double) (aux_head - aux_tail)) / ((double) (aux_size));
              if (aux_util > aux_util_max) {
                aux_util_max = aux_util;
              }
#if defined(EN_PTRACE_UNWIND) && !defined(EN_PTRACE_BRK)
              if ((__atomic_load_n(&perfed_status, __ATOMIC_ACQUIRE) == PERFED_STATUS_RUNNING) && (intel_pt_status == INTEL_PT_STATUS_ENABLE) && (unwind_queue[ unwind_queue_head ].no_insts == 0u)) {
                perfed_ptrace_tsc = read_tsc();

                errno = 0;
                ret   = ptrace(PTRACE_ATTACH, perfed_pid, NULL, NULL);
                if (ret == -1l) {
                  fprintf(stderr, "PTRACE_ATTACH failed %s\n", strerror(errno)); for (;;) {}
                } else {
waitpid_again_2:
                  const pid_t perfed_pid_wait = waitpid(perfed_pid, &status, 0);

                  if (perfed_pid_wait == perfed_pid) {
                    if (WIFSTOPPED(status)) {
                      const int sig = WSTOPSIG(status);

                      if (sig == SIGSTOP) {
                        unwind_insts_t* unwind_insts = NULL;

                        perfed_attach_tsc = read_tsc();
                        __atomic_store_n(&perfed_status, PERFED_STATUS_RUNNING_PTRACING, __ATOMIC_RELEASE);

                        errno = 0;
                        ret   = ptrace(PTRACE_GETREGS, perfed_pid, NULL, &perfed_uregs);
                        if (ret == -1l) {
                          fprintf(stderr, "PTRACE_GETREGS failed %s\n", strerror(errno)); for (;;) {}
                        } else {
                          //const unsigned long long u = read_tsc();

                          unwind_insts = unwind(perfed_pid, &perfed_uregs);
                          //fprintf(stdout, "unwinding %6u frames in %12.2lf us\n", unwind_insts->no_insts, ((double) (read_tsc() - u)) * tsc_hz_ns / 1000.0);
                        }
                        errno = 0;
                        ret   = ptrace(PTRACE_DETACH, perfed_pid, NULL, NULL);
                        if (ret == -1l) {
                          fprintf(stderr, "PTRACE_DETACH failed %s\n", strerror(errno)); for (;;) {}
                        }

                        perfed_detach_tsc = read_tsc();
                        __atomic_store_n(&perfed_status, PERFED_STATUS_RUNNING, __ATOMIC_RELEASE);

                        if (unwind_insts != NULL) {
                          unwind_insts->ptrace_tsc = perfed_ptrace_tsc;
                          unwind_insts->attach_tsc = perfed_attach_tsc;
                          unwind_insts->detach_tsc = perfed_detach_tsc;

#if defined(PRINT_RECORD)
                          fprintf(stdout,
                                  "attach = %12.2lf us :: %6u %6u :: \e[0;31m%12.5lf\e[0m\n",
                                  ((double) (perfed_detach_tsc - perfed_attach_tsc)) * tsc_hz_ns / 1000.0,
                                  unwind_queue_tail,
                                  unwind_queue_head,
                                  aux_util);
#endif
                        }
                      } else {
                        if (ptrace(PTRACE_CONT, perfed_pid, NULL, sig) == -1l) {
                          fprintf(stderr, "PTRACE_CONT failed %s\n", strerror(errno)); for (;;) {}
                        }
                        goto waitpid_again_2;
                      }
                    } else {
                      fprintf(stderr, "WIFSTOPPED failed\n"); for (;;) {}
                    }
                  } else {
                    fprintf(stderr, "waitpid failed :: %d vs %d\n", perfed_pid, perfed_pid_wait); for (;;) {}
                  }
                }
              }
#endif

              no_record_aux++;
              sz_record_aux += rc_aux_size;
#if defined(PRINT_RECORD)
              fprintf(stdout,
                      "     RECORD_AUX :: %20llu %12u %12u \e[0;31m%12llu %12.5lf %12.5lf\e[0m %6u\n",
                      perf_record->record_aux.id.time,
                      perf_record->record_aux.id.cpu,
                      perf_record->record_aux.id.tid,
                      rc_aux_size,
                      aux_util,
                      aux_util_max,
                      no_record_aux);
#endif

              if (perf_record->record_aux.flags == 0llu) {
                if (((rc_aux_offset % aux_size) + rc_aux_size) > aux_size) {
                  __u64       j   = 0llu;
                  const __u64 j_a = AUX_ALIGNMENT * (rc_aux_size / AUX_ALIGNMENT);
                  const __u64 j_b = rc_aux_size % AUX_ALIGNMENT;

                  // Some sanity checks
                  if (rc_aux_size > AUX_BUFFER_SIZE) {
                    fprintf(stderr,
                            "PERF_RECORD_AUX aux_buffer error :: %10llu vs %10llu!\n",
                            AUX_BUFFER_SIZE,
                            rc_aux_size); for (;;) {}
                  }
                  // Perform non-temporal copy
                  for (j = 0llu; j < j_a; j += AUX_ALIGNMENT) {
                    const __u64 j_c = (j + rc_aux_offset) % aux_size;

                    if (j_c + AUX_ALIGNMENT <= aux_size) {
#if (AUX_MEMCPY == AUX_MEMCPY_SSE)
                      __m128i* dst = ((__m128i*) (&aux_buffer[ j ]));
                      __m128i* src = ((__m128i*) (&perf_aux_buffer[ j_c ]));

                      _mm_stream_si128(dst, _mm_loadu_si128(src));
#elif (AUX_MEMCPY == AUX_MEMCPY_AVX)
                      __m256i* dst = ((__m256i*) (&aux_buffer[ j ]));
                      __m256i* src = ((__m256i*) (&perf_aux_buffer[ j_c ]));

                      _mm256_stream_si256(dst, _mm256_loadu_si256(src));
#else
#endif
                    } else {
                      for (__u64 k = 0llu; k < AUX_ALIGNMENT; k++) {
                        aux_buffer[ j + k ] = perf_aux_buffer[ (j + k + rc_aux_offset) % aux_size ];
                      }
                    }
                  }
                  for (__u64 k = 0llu; k < j_b; k++) {
                    aux_buffer[ j + k ] = perf_aux_buffer[ (j + k + rc_aux_offset) % aux_size ];
                  }
                  // Commit all non-temporal stores
                  _mm_sfence();

                  (void) intel_pt_decode(((unsigned char*) (&aux_buffer[ 0u ])),
                                         ((unsigned long long int) (rc_aux_size)),
                                         aux_head,
                                         &perf_metadata->aux_head);
                } else {
                  (void) intel_pt_decode(((unsigned char*) (&perf_aux_buffer[ rc_aux_offset % aux_size ])),
                                         ((unsigned long long int) (rc_aux_size)),
                                         aux_head,
                                         &perf_metadata->aux_head);
                }

                __atomic_store_n(&perf_metadata->aux_tail, rc_aux_offset + rc_aux_size, __ATOMIC_RELEASE);
              }
              if (perf_record->record_aux.flags != 0llu) {
                __atomic_store_n(&perfed_status, PERFED_STATUS_ENDING_FULL_AUX_BUFFER, __ATOMIC_RELEASE);
              }
            } break;

            case PERF_RECORD_ITRACE_START: {
#if defined(PRINT_RECORD)
              fprintf(stdout,
                      "     ITRACE_START :: %20s %12u %12u\n",
                      "",
                      perf_record->record_itrace_start.pid,
                      perf_record->record_itrace_start.tid);
#endif
            } break;

            case PERF_RECORD_LOST_SAMPLES: {
              if (perf_record->record_lost_samples.id.tid != ((__u32) (perfed_pid))) {
                break;
              }

#if defined(PRINT_RECORD)
              fprintf(stdout,
                      "RECORD_LOST_SAMPLES :: %20llu %12.3lf ns\n",
                      perf_record->record_lost_samples.id.time,
                      ((double) (perf_record->record_lost_samples.lost)) * tsc_hz_ns);
#endif
            } break;

#if defined(EN_SW_UTIL)
            case PERF_RECORD_SWITCH: {
              memcpy(&switch_id, &perf_record->record_switch.id, sizeof(sample_id_t));
              if (switch_id.tid != ((__u32) (perfed_pid))) {
                break;
              }

              goto do_switch_util;
            } break;

            case PERF_RECORD_SWITCH_CPU_WIDE: {
              memcpy(&switch_id, &perf_record->record_switch_wide.id, sizeof(sample_id_t));
              if (switch_id.tid != ((__u32) (perfed_pid))) {
                break;
              }

do_switch_util:
              switch_ref = switch_id.time;
              if (no_record_switch == 0u) {
                switch_in       = 0llu;
                last_switch_out = switch_ref;
                switch_out      = 0llu;
                last_switch_in  = switch_ref;
                switch_util     = 0.0;
              } else {
                if (perf_header.misc & (PERF_RECORD_MISC_SWITCH_OUT | PERF_RECORD_MISC_SWITCH_OUT_PREEMPT)) {
                  switch_in       += switch_ref - last_switch_in;
                  last_switch_out  = switch_ref;
                } else {
                  switch_out     += switch_ref - last_switch_out;
                  last_switch_in  = switch_ref;
                }
                switch_util = ((double) (switch_in)) / ((double) (switch_in + switch_out));
              }

              no_record_switch++;
#if defined(PRINT_RECORD)
              fprintf(stdout,
                      "    RECORD_SWITCH :: %20llu %12u %12u \e[0;31m%12.5lf\e[0m %14s :: %6u\n",
                      switch_id.time,
                      switch_id.cpu,
                      switch_id.tid,
                      switch_util,
                      (perf_header.misc & (PERF_RECORD_MISC_SWITCH_OUT | PERF_RECORD_MISC_SWITCH_OUT_PREEMPT)) ? ("ON  -> OFF") : ("OFF ->  ON"),
                      no_record_switch);
#endif

              if (sw_util_queue[ sw_util_queue_head ].tsc == 0llu) {
                sw_util_queue[ sw_util_queue_head ] = (sw_util_t) {
                  .tsc  = switch_id.time,
                  .out  = (perf_header.misc & (PERF_RECORD_MISC_SWITCH_OUT | PERF_RECORD_MISC_SWITCH_OUT_PREEMPT)) ? (1u) : (0u),
                  .util = switch_util
                };
                sw_util_queue_head = (sw_util_queue_head + 1u) % SW_UTIL_QUEUE_LEN;
              }
            } break;
#endif

            default: {
              fprintf(stdout, "    RECORD_xxxxxx :: %2u\n", perf_header.type);
            } break;
          }
        }
      }

      if (__atomic_load_n(&perfed_status, __ATOMIC_ACQUIRE) != PERFED_STATUS_RUNNING) {
        fprintf(stdout, "Disabling Intel PT at %20.2lf due to %d ...\n", ((double) (read_tsc())), perfed_status);

        fprintf(stdout, "no_record_aux = %u\n", no_record_aux);
        fprintf(stdout, "sz_record_aux = %llu MB\n", sz_record_aux / ONE_MB);

        break;
      }
    }
  } else {
    fprintf(stderr, "pthread_setaffinity_np failed %s\n", strerror(ret));
  }

#if defined(EN_PTRACE_BRK)
  // Disarm the breakpoints as soon as possible
  brk_close();
#endif
#if defined(EN_PMU)
  // Disable the PMU counters as soon as possible
  pmu_close();
#endif
  intel_pt_disable(perfing_fd);
  if (munmap(perf_aux_buffer, perf_metadata->aux_size) != 0) {
    fprintf(stderr, "munmap AUX failed %s\n", strerror(errno));
  }
  if (munmap(perf_metadata, MMAP_SIZE) != 0) {
    fprintf(stderr, "munmap DATA failed %s\n", strerror(errno));
  }
  free(data_buffer);
  free(aux_buffer);
#if defined(EN_PTRACE_UNWIND)
  unwind_close();
#endif
  xed_close();
  kmod_close();

  pthread_exit(NULL);
}

static void perfing_setup(void) {
  int       ret;
  pthread_t perfing_thread;

  ret = pthread_create(&perfing_thread, NULL, perfing_main, NULL);
  if (ret == 0) {
    cpu_set_t cpu_set;

    CPU_ZERO(&cpu_set);
    CPU_SET(0, &cpu_set);
    sched_setaffinity(0, sizeof(cpu_set), &cpu_set);

    pthread_join(perfing_thread, NULL);
  } else {
    fprintf(stderr, "pthread_create failed %s\n", strerror(ret));
  }
}

static void perfed_setup(void) {
  int       ret;
  cpu_set_t cpu_set;

  CPU_ZERO(&cpu_set);
  CPU_SET(perfed_cpu, &cpu_set);

  ret = sched_setaffinity(0, sizeof(cpu_set), &cpu_set);
  if (ret == 0) {
    struct perf_event_attr perf_attrs;

    memset(&perf_attrs, 0, sizeof(perf_attrs));
    perf_attrs.type           = ((__u32) (INTEL_PT_TYPE));
    perf_attrs.size           = sizeof(struct perf_event_attr);
    perf_attrs.config         = INTEL_PT_CONFIG;
    perf_attrs.sample_period  = 1llu;
    perf_attrs.sample_type    = PERF_SAMPLE_IP   |
                                PERF_SAMPLE_TID  |
                                PERF_SAMPLE_TIME |
                                PERF_SAMPLE_CPU;
    perf_attrs.read_format    = PERF_FORMAT_ID;
    perf_attrs.disabled       = 1;
    //perf_attrs.pinned         = 1;
    //perf_attrs.exclusive      = 1;
#if defined(EN_VMLINUX)
    perf_attrs.exclude_kernel = 0;
#else
    perf_attrs.exclude_kernel = 1;
#endif
    //perf_attrs.exclude_hv     = 1;
    //perf_attrs.exclude_idle   = 1;
    perf_attrs.mmap           = 1;
    perf_attrs.comm           = 1;
    perf_attrs.precise_ip     = 3;
    perf_attrs.mmap_data      = 1;
    perf_attrs.sample_id_all  = 1;
    //perf_attrs.exclude_host   = 1;
    //perf_attrs.exclude_guest  = 1;
    perf_attrs.mmap2          = 1;
    perf_attrs.comm_exec      = 1;
    perf_attrs.use_clockid    = 1;
#if defined(EN_SW_UTIL)
    perf_attrs.context_switch = 1;
#else
    perf_attrs.context_switch = 0;
#endif
    perf_attrs.ksymbol        = 1;
    perf_attrs.bpf_event      = 1;
    //perf_attrs.aux_output     = 1;
    perf_attrs.text_poke      = 1;
    perf_attrs.clockid        = ((__s32) (PERF_ATTR_CLOCK_ID));
    perf_attrs.aux_watermark  = ONE_MB;

    perfing_fd = syscall(SYS_perf_event_open,
                         &perf_attrs,
#if defined(EN_VMLINUX) && defined(EN_VMLINUX_WIDE)
                         -1,
#else
                         perfed_pid,
#endif
                         perfed_cpu,
                         -1,
                         PERF_FLAG_FD_CLOEXEC);
    fprintf(stdout, "Confing Intel PT at %20.2lf ...\n", ((double) (read_tsc())));
    if (perfing_fd != -1) {
      void* p = mmap(NULL,
                     MMAP_SIZE,
                     PROT_READ | PROT_WRITE,
                     MAP_SHARED,
                     perfing_fd,
                     0);
      if (p != MAP_FAILED) {
        perf_metadata = ((struct perf_event_mmap_page* ) (p));

        perf_metadata->aux_offset = perf_metadata->data_offset + perf_metadata->data_size;
        perf_metadata->aux_size   = MMAP_AUX_SIZE;
        p = mmap(NULL,
                 perf_metadata->aux_size,
                 PROT_READ | PROT_WRITE,
                 MAP_SHARED,
                 perfing_fd,
                 ((off_t) (perf_metadata->aux_offset)));
        if (p != MAP_FAILED) {
          perfed_msr();

          fprintf(stdout, "perf_metadata->data_head   = %10llu\n", perf_metadata->data_head);
          fprintf(stdout, "perf_metadata->data_tail   = %10llu\n", perf_metadata->data_tail);
          fprintf(stdout, "perf_metadata->data_offset = %10llu\n", perf_metadata->data_offset);
          fprintf(stdout, "perf_metadata->data_size   = %10llu MB\n", perf_metadata->data_size / ONE_MB);
          fprintf(stdout, "perf_metadata->aux_head    = %10llu\n", perf_metadata->aux_head);
          fprintf(stdout, "perf_metadata->aux_tail    = %10llu\n", perf_metadata->aux_tail);
          fprintf(stdout, "perf_metadata->aux_offset  = %10llu MB\n", perf_metadata->aux_offset / ONE_MB);
          fprintf(stdout, "perf_metadata->aux_size    = %10llu MB\n", perf_metadata->aux_size / ONE_MB);

          perf_data_buffer = &((__u8*) (perf_metadata))[ perf_metadata->data_offset ];
          perf_aux_buffer  = ((__u8*) (p));
          perfing_setup();
        } else {
          fprintf(stderr, "mmap AUX failed %s\n", strerror(errno));
        }
      } else {
        fprintf(stderr, "mmap DATA failed %s\n", strerror(errno));
      }
    } else {
      fprintf(stderr, "perf_event_open failed %s\n", strerror(errno));
    }
  } else {
    fprintf(stderr, "sched_setaffinity failed %s\n", strerror(errno));
  }
}

static void sig_action_SIGSEGV(int sig_no __attribute__((unused)), siginfo_t* sig_info __attribute__((unused)), void* u_ctx __attribute__((unused))) {
  const char msg[] = "Mapping Invalid\n";

  write(STDERR_FILENO, msg, sizeof(msg) - 1u);
  __atomic_store_n(&perfed_status, PERFED_STATUS_SIG_MAPPING_INVALID, __ATOMIC_RELEASE);
  for (;;) {}
}

static void sig_action_SIGINT(int sig_no __attribute__((unused)), siginfo_t* sig_info __attribute__((unused)), void* u_ctx __attribute__((unused))) {
  const char msg[] = "Ctrl + C\n";

  write(STDERR_FILENO, msg, sizeof(msg) - 1u);
  __atomic_store_n(&perfed_status, PERFED_STATUS_SIG_INT, __ATOMIC_RELEASE);
}

static void sig_action_SIGRT(int sig_no, siginfo_t* sig_info __attribute__((unused)), void* u_ctx __attribute__((unused))) {
  if (sig_no == SIGRTMIN + 0) {
    const char msg[] = "Mapping Modified\n";

    write(STDERR_FILENO, msg, sizeof(msg) - 1u);
    __atomic_store_n(&perfed_status, PERFED_STATUS_SIG_MAPPING_MODIFIED, __ATOMIC_RELEASE);
  } else if (sig_no == SIGRTMIN + 1) {
    const char msg[] = "Mapping Busy\n";

    write(STDERR_FILENO, msg, sizeof(msg) - 1u);
    __atomic_store_n(&perfed_status, PERFED_STATUS_SIG_MAPPING_BUSY, __ATOMIC_RELEASE);
  }
}

int main(int argc, char *argv[ ]) {
  struct sigaction sig_action;

  mallopt(M_MMAP_THRESHOLD, 0);

  memset(&sig_action, 0, sizeof(sig_action));
  sig_action.sa_flags     = SA_SIGINFO;
  sig_action.sa_sigaction = &sig_action_SIGSEGV;
  sigaction(SIGSEGV, &sig_action, NULL);

  memset(&sig_action, 0, sizeof(sig_action));
  sig_action.sa_flags     = SA_SIGINFO;
  sig_action.sa_sigaction = &sig_action_SIGINT;
  sigaction(SIGINT, &sig_action, NULL);

  memset(&sig_action, 0, sizeof(sig_action));
  sig_action.sa_flags     = SA_SIGINFO;
  sig_action.sa_sigaction = &sig_action_SIGRT;
  sigaction(SIGRTMIN + 0, &sig_action, NULL);
  sigaction(SIGRTMIN + 1, &sig_action, NULL);

  // No SIGCHLD for the stops of perfed_pid. waitpid is still woken by the kernel.
  // Otherwise, every ptrace stop queues a SIGCHLD (blocked in perfing_main and brking_main) that wakes the main thread.
  memset(&sig_action, 0, sizeof(sig_action));
  sig_action.sa_handler = SIG_DFL;
  sig_action.sa_flags   = SA_NOCLDSTOP;
  sigemptyset(&sig_action.sa_mask);
  sigaction(SIGCHLD, &sig_action, NULL);

#if defined(EN_PTRACE_BRK)
  if (argc >= 5) {
#else
  if (argc >= 4) {
#endif
    perfed_pid  = atoi(argv[ 1u ]);
    perfed_cpu  = atoi(argv[ 2u ]);
    perfing_cpu = atoi(argv[ 3u ]);
#if defined(EN_PTRACE_BRK)
    brking_cpu  = atoi(argv[ 4u ]);
#endif

    if (perfed_pid >= 1) {
      char  tmp[ TASK_COMM_LEN ];
      FILE* fp;

      snprintf(&tmp[ 0u ], sizeof(tmp), "/proc/%d/comm", perfed_pid);
      fp = fopen(&tmp[ 0u ], "r");
      if (fp != NULL) {
        fscanf(fp, "%s", &perfed_name[ 0u ]);

        fclose(fp);
      }
    }
    {
      unsigned int eax;
      unsigned int ebx;
      unsigned int ecx;
      unsigned int edx;

      // Leaf 00H
      eax = 0u; ebx = 0u; ecx = 0u; edx = 0u;
      __get_cpuid(0x00u, &eax, &ebx, &ecx, &edx);
      fprintf(stdout,
              "CPUID 00H :: %08x %.4s%.4s%.4s\n",
              eax, ((char*) (&ebx)), ((char*) (&edx)), ((char*) (&ecx)));
      // Leaf 01H
      eax = 0u; ebx = 0u; ecx = 0u; edx = 0u;
      __get_cpuid(0x01u, &eax, &ebx, &ecx, &edx);
      fprintf(stdout,
              "CPUID 01H :: %08x %08x %08x %08x :: %4u %4u %4u\n",
              eax, ebx, ecx, edx,
              (eax >> 0u) & 0x0Fu,                                    // Stepping
              (((eax >> 16u) & 0x0Fu) << 4u) + ((eax >> 4u) & 0x0Fu), // Model
              ((eax >> 20u) & 0xFFu) + ((eax >> 8u) & 0x0Fu));        // Family
      // Leaf 80000002H
      eax = 0u; ebx = 0u; ecx = 0u; edx = 0u;
      __get_cpuid(0x80000002u, &eax, &ebx, &ecx, &edx);
      fprintf(stdout,
              "CPUID 0x80000002u :: %.4s %.4s%.4s%.4s\n",
              ((char*) (&eax)), ((char*) (&ebx)), ((char*) (&ecx)), ((char*) (&edx)));
      // Leaf 80000003H
      eax = 0u; ebx = 0u; ecx = 0u; edx = 0u;
      __get_cpuid(0x80000003u, &eax, &ebx, &ecx, &edx);
      fprintf(stdout,
              "CPUID 0x80000003u :: %.4s %.4s%.4s%.4s\n",
              ((char*) (&eax)), ((char*) (&ebx)), ((char*) (&ecx)), ((char*) (&edx)));
      // Leaf 80000004H
      eax = 0u; ebx = 0u; ecx = 0u; edx = 0u;
      __get_cpuid(0x80000004u, &eax, &ebx, &ecx, &edx);
      fprintf(stdout,
              "CPUID 0x80000004u :: %.4s %.4s%.4s%.4s\n",
              ((char*) (&eax)), ((char*) (&ebx)), ((char*) (&ecx)), ((char*) (&edx)));
      // Leaf 07H :: ECX = 0
      eax = 0u; ebx = 0u; ecx = 0u; edx = 0u;
      __get_cpuid_count(0x07u, 0x00, &eax, &ebx, &ecx, &edx);
      fprintf(stdout,
              "CPUID 07H :: %08x %08x %08x %08x :: %s\n",
              eax, ebx, ecx, edx,
              (ebx & (1u << 25u)) ? "Intel_PT" : "");
      // Leaf 0AH
      eax = 0u; ebx = 0u; ecx = 0u; edx = 0u;
      __get_cpuid(0x0Au, &eax, &ebx, &ecx, &edx);
      fprintf(stdout,
              "CPUID 0AH :: %08x %08x %08x %08x :: vPMU = %u :: noGPMUs = %u %u :: noFPMUs = %u %u\n",
              eax, ebx, ecx, edx,
              (eax >>  0u) & 0xFFu,
              (eax >>  8u) & 0xFFu,
              (eax >> 16u) & 0xFFu,
              (edx >>  0u) & 0x1Fu,
              (edx >>  5u) & 0xFFu);
      // Leaf 14H :: ECX = 0
      eax = 0u; ebx = 0u; ecx = 0u; edx = 0u;
      __get_cpuid_count(0x14u, 0x00, &eax, &ebx, &ecx, &edx);
      fprintf(stdout,
              "CPUID 14H :: %08x %08x %08x %08x\n",
              eax, ebx, ecx, edx);
      fprintf(stdout, "\tCR3 Filtering Support = %02x\n", (ebx >> 0u) & 0x01u);
      fprintf(stdout, "\tConfigurable PSB      = %02x\n", (ebx >> 1u) & 0x01u);
      fprintf(stdout, "\tIP Filtering Support  = %02x\n", (ebx >> 2u) & 0x01u);
      fprintf(stdout, "\tMTC Support           = %02x\n", (ebx >> 3u) & 0x01u);
      fprintf(stdout, "\tPTWRITE Support       = %02x\n", (ebx >> 4u) & 0x01u);
      fprintf(stdout, "\tEvent Trace Support   = %02x\n", (ebx >> 7u) & 0x01u);
      fprintf(stdout, "\tTNT Disable Support   = %02x\n", (ebx >> 8u) & 0x01u);
      fprintf(stdout, "\tToPA Output Support   = %02x\n", (ecx >> 0u) & 0x01u);
      fprintf(stdout, "\tToPA M Output Entries = %02x\n", (ecx >> 1u) & 0x01u);
      // Leaf 14H :: ECX = 1
      eax = 0u; ebx = 0u; ecx = 0u; edx = 0u;
      __get_cpuid_count(0x14u, 0x01, &eax, &ebx, &ecx, &edx);
      fprintf(stdout,
              "CPUID 14H :: %08x %08x %08x %08x\n",
              eax, ebx, ecx, edx);
      fprintf(stdout, "\tMTC Period Bitmap    = %04x\n", (eax >> 16u) & 0xFFFFu);
      fprintf(stdout, "\tCYC Threshold Bitmap = %04x\n", (ebx >>  0u) & 0xFFFFu);
      fprintf(stdout, "\tPSB Period Bitmap    = %04x\n", (ebx >> 16u) & 0xFFFFu);
      // Leaf 15H
      eax = 0u; ebx = 0u; ecx = 0u; edx = 0u;
      __get_cpuid(0x15u, &eax, &ebx, &ecx, &edx);
      fprintf(stdout,
              "CPUID 15H :: %08x %08x %08x %08x :: TSC     = %12u Hz :: %12.5lf\n",
              eax, ebx, ecx, edx,
              ecx * (ebx / eax),
              ((double) (ecx * (ebx / eax))) / 1e9);
      tsc_ratio = ((unsigned long long int) (ebx / eax));
      tsc_hz    = ((unsigned long long int) (ecx)) * tsc_ratio;
      tsc_hz_ns = 1e9 / ((double) (tsc_hz));
      // Leaf 16H
      eax = 0u; ebx = 0u; ecx = 0u; edx = 0u;
      __get_cpuid(0x16u, &eax, &ebx, &ecx, &edx);
      fprintf(stdout,
              "CPUID 16H :: %08x %08x %08x %08x :: Base Freq = %12u MHz Max Freq = %12u MHz Bus Freq = %12u MHz\n",
              eax, ebx, ecx, edx,
              eax & 0xFFFFu,
              ebx & 0xFFFFu,
              ecx & 0xFFFFu);
      base_hz = ((unsigned long long int) (eax & 0xFFFFu)) * 1000000llu;
      bus_hz  = ((unsigned long long int) (ecx & 0xFFFFu)) * 1000000llu;

      fprintf(stdout, "TSC  = %12llu %12llu %12.5lf\n", tsc_hz, tsc_ratio, tsc_hz_ns);
      fprintf(stdout, "BASE = %12llu\n", base_hz);
      fprintf(stdout, "BUS  = %12llu\n", bus_hz);
    }

    perfed_setup();
  } else {
    fprintf(stdout, "Not enough arguments\n");
  }

  fprintf(stdout, "Done!\n");
  fflush(stdout);
  return 0;
}
