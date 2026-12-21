#include "brk.h"
#include "xed.h"
#include "utils.h"

#include <stdio.h>
#include <string.h>
#include <stddef.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>

#include <sys/wait.h>
#include <sys/ptrace.h>
#include <sys/user.h>

#include <linux/hw_breakpoint.h>

#define MAX_NO_BRKS (4u)

typedef struct {
  unsigned long long int addr;
  char                   binary[ 256u ];
} brk_t;

static brk_t brks[ MAX_NO_BRKS ] = {
  [ 0u ]                         = {
    .addr                        = 0x000AD440llu, // malloc - call
    .binary                      = "libc.so.6"
  },
  [ 1u ]                         = {
    .addr                        = 0x000AD54Ellu, // malloc - ret
    .binary                      = "libc.so.6"
  },
  [ 2u ]                         = {
    .addr                        = 0x000AD5CFllu, // malloc - ret
    .binary                      = "libc.so.6"
  },
  [ 3u ]                         = {
    .addr                        = 0x000ADB20llu, // free - call
    .binary                      = "libc.so.6"
  }
};

int                   brking_cpu;
volatile brk_status_t brk_status = BRK_STATUS_THREAD_NOT_CREATED;

brk_info_t   brk_queue[ BRK_QUEUE_LEN ];
unsigned int brk_queue_head;
unsigned int brk_queue_tail;

static void* brking_main(void* args) {
  const int perfed_pid = *((int*) (args));

  // The brking thread blocks all signals, so they are delivered to the main thread.
  // As such, the waitpid calls can't fail with EINTR.
  // waitpid still reports every tracee stop: hardware breakpoints and any signal sent to
  // perfed_pid. Those signals are forwarded to perfed_pid with PTRACE_CONT.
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
    pthread_setname_np(pthread_self(), "brking_main");
  }

  int          ret;
  cpu_set_t    cpu_set;
  int          status;
  unsigned int brk_queue_is_full = 0u;
  unsigned int no_skipped_brks   = 0u;

  CPU_ZERO(&cpu_set);
  CPU_SET(brking_cpu, &cpu_set);

  ret = pthread_setaffinity_np(pthread_self(), sizeof(cpu_set), &cpu_set);
  if (ret == 0) {
    // Setting up the DR0-3 and DR7 registers
    if (ptrace(PTRACE_ATTACH, perfed_pid, NULL, NULL) != -1l) {
waitpid_again:
      if ((waitpid(perfed_pid, &status, 0) == perfed_pid) && (WIFSTOPPED(status))) {
        const int sig = WSTOPSIG(status);

        if (sig != SIGSTOP) {
          if (ptrace(PTRACE_CONT, perfed_pid, NULL, sig) == -1l) {
            fprintf(stderr, "PTRACE_CONT failed %s\n", strerror(errno)); for (;;) {}
          }
          goto waitpid_again;
        }

        const unsigned long long int dr7 = (1llu <<  0llu) | (1llu <<  2llu) | (1llu <<  4llu) | (1llu <<  6llu) |
                                           (0llu << 16llu) | (0llu << 20llu) | (0llu << 24llu) | (0llu << 28llu) |
                                           (0llu << 18llu) | (0llu << 22llu) | (0llu << 26llu) | (0llu << 30llu);

        for (unsigned int i = 0u; i < MAX_NO_BRKS; i++) {
          if (ptrace(PTRACE_POKEUSER, perfed_pid, offsetof(struct user, u_debugreg[ i ]), brks[ i ].addr) == -1l) {
            fprintf(stderr, "PTRACE_POKEUSER DR[ %2u ] failed %s\n", i, strerror(errno)); for (;;) {}
          } else {
            fprintf(stdout, "Breakpoint at %16llx in %s\n", brks[ i ].addr, brks[ i ].binary);
          }
        }
        if (ptrace(PTRACE_POKEUSER, perfed_pid, offsetof(struct user, u_debugreg[ 7u ]), dr7) == -1l) {
          fprintf(stderr, "PTRACE_POKEUSER DR[  7 ] failed %s\n", strerror(errno)); for (;;) {}
        }
        if (ptrace(PTRACE_CONT, perfed_pid, 0, NULL) == -1l) {
          fprintf(stderr, "PTRACE_CONT failed %s\n", strerror(errno)); for (;;) {}
        }
      } else {
        fprintf(stderr, "waitpid failed\n"); for (;;) {}
      }
    } else {
      fprintf(stderr, "PTRACE_ATTACH failed %s\n", strerror(errno)); for (;;) {}
    }
    __atomic_store_n(&brk_status, BRK_STATUS_THREAD_RUNNING, __ATOMIC_RELEASE);

    for (;;) {
      if ((waitpid(perfed_pid, &status, 0) == perfed_pid) && (WIFSTOPPED(status))) {
        const int    sig           = WSTOPSIG(status);
        unsigned int sig_is_hw_brk = 0u;

        if (sig == SIGTRAP) {
          siginfo_t sig_info;

          // This sig can be a possible hw brk
          sig_is_hw_brk = 1u;
          if (ptrace(PTRACE_GETSIGINFO, perfed_pid, 0, &sig_info) != -1l) {
            if (sig_info.si_code == TRAP_HWBKPT) {
              // This sig for sure is a hw brk
              sig_is_hw_brk = 2u;

              for (unsigned int i = 0u; i < MAX_NO_BRKS; i++) {
                if (brks[ i ].addr == ((unsigned long long int) (sig_info.si_addr))) {
                  const unsigned long long int brk_tsc  = read_tsc();
                  brk_info_t* const            brk_info = &brk_queue[ brk_queue_head ];

                  if (__atomic_load_n(&brk_info->tsc, __ATOMIC_ACQUIRE) == 0llu) {
                    if (ptrace(PTRACE_GETREGS, perfed_pid, NULL, &brk_info->uregs) != -1l) {
#if defined(EN_PTRACE_UNWIND)
                      brk_info->unwind_insts = unwind(perfed_pid, &brk_info->uregs);
#endif
                      brk_info->addr = brks[ i ].addr;
                      brk_queue_head = (brk_queue_head + 1u) % BRK_QUEUE_LEN;
                      __atomic_store_n(&brk_info->tsc, brk_tsc, __ATOMIC_RELEASE);
                    } else {
                      fprintf(stderr, "PTRACE_GETREGS failed %s\n", strerror(errno)); for (;;) {}
                    }
                  } else {
#if !defined(EN_INTEL_PT_ONLINE)
                    brk_queue_is_full = 1u;
                    __atomic_store_n(&brk_status, BRK_STATUS_THREAD_CLEANING, __ATOMIC_RELEASE);
#else
                    no_skipped_brks++;
#endif
                  }
                  break;
                }
              }
            }
          } else {
            fprintf(stderr, "PTRACE_GETSIGINFO failed %s\n", strerror(errno)); for (;;) {}
          }
        }

        if (__atomic_load_n(&brk_status, __ATOMIC_ACQUIRE) == BRK_STATUS_THREAD_CLEANING) {
          // The cleaning of the DR7 register
          if (ptrace(PTRACE_POKEUSER, perfed_pid, offsetof(struct user, u_debugreg[ 7u ]), 0llu) == -1l) {
            fprintf(stderr, "PTRACE_POKEUSER DR[  7 ] failed %s\n", strerror(errno)); for (;;) {}
          }
          if (ptrace(PTRACE_DETACH, perfed_pid, NULL, (sig_is_hw_brk == 2u) ? (0) : (sig)) == -1l) {
            fprintf(stderr, "PTRACE_DETACH failed %s\n", strerror(errno)); for (;;) {}
          }
          break;
        }
        if (ptrace(PTRACE_CONT, perfed_pid, 0, (sig_is_hw_brk == 2u) ? (0) : (sig)) == -1l) {
          fprintf(stderr, "PTRACE_CONT failed %s\n", strerror(errno)); for (;;) {}
        }
      } else {
        if (__atomic_load_n(&brk_status, __ATOMIC_ACQUIRE) == BRK_STATUS_THREAD_CLEANING) {
          break;
        }
      }
    }
  } else {
    fprintf(stderr, "pthread_setaffinity_np failed %s\n", strerror(ret));
  }

  fprintf(stdout, "no_skipped_brks = %6u\n", no_skipped_brks);
  if (brk_queue_is_full == 1u) {
    __atomic_store_n(&perfed_status, PERFED_STATUS_ENDING_FULL_BRK_BUFFER, __ATOMIC_RELEASE);
  }
  __atomic_store_n(&brk_status, BRK_STATUS_THREAD_KILLED, __ATOMIC_RELEASE);
  pthread_exit(NULL);
}

void add_brk(const inst_t* const inst) {
  if (inst == NULL) {
    return;
  }

  const unsigned long long int brk_addr = inst->addr - inst->base_addr;

  for (unsigned int i = 0u; i < MAX_NO_BRKS; i++) {
    if ((brk_addr == brks[ i ].addr) && (strcmp(inst->binary, brks[ i ].binary) == 0)) {
      brks[ i ].addr = inst->addr;

      break;
    }
  }
}

void perfed_brks(const int perfed_pid) {
  int       ret;
  pthread_t brking_thread;

  ret = pthread_create(&brking_thread, NULL, brking_main, ((void*) (&perfed_pid)));
  if (ret == 0) {
    while (__atomic_load_n(&brk_status, __ATOMIC_ACQUIRE) != BRK_STATUS_THREAD_RUNNING) {}
  } else {
    fprintf(stderr, "pthread_create failed %s\n", strerror(ret));
  }
}

void brk_close(void) {
  brk_status_t expected_brk_status = BRK_STATUS_THREAD_RUNNING;

  if (__atomic_compare_exchange_n(&brk_status, &expected_brk_status, BRK_STATUS_THREAD_CLEANING, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST) == 0) {
    if ((expected_brk_status == BRK_STATUS_THREAD_NOT_CREATED) || (expected_brk_status == BRK_STATUS_THREAD_KILLED)) {
      return;
    }
  }
  while (__atomic_load_n(&brk_status, __ATOMIC_ACQUIRE) != BRK_STATUS_THREAD_KILLED) {}
}
