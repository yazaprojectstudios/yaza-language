/*
 * YAZA Soft-RT / Linux RT-PREEMPT Runtime v1.
 * Provides scheduling priority configuration, memory locking, CPU pinning, and high-resolution
 * absolute monotonic sleep for deterministic control loops.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#if defined(__linux__)
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <sys/mman.h>
#include <time.h>
#elif defined(__APPLE__)
#include <pthread/qos.h>
#include <sched.h>
#include <time.h>
#endif

int32_t yaza_rt_preempt_v1_configure(int64_t priority, int64_t mlock_flag, int64_t cpu_pin,
                                     YazaTextV1 **out_info, char **out_error) {
    if (out_info == NULL || out_error == NULL) return 0;
    *out_info = NULL;
    *out_error = NULL;
    if (priority < 0 || priority > 99) {
        *out_error = (char *)"rt_configure: priority must be 0..99";
        return 0;
    }
#if defined(__linux__)
    char buf[160];
    const char *mlock_status = "skipped";
    if (mlock_flag != 0) {
        if (mlockall(MCL_CURRENT | MCL_FUTURE) == 0) {
            mlock_status = "ok";
        } else {
            mlock_status = (errno == EPERM) ? "eperm" : "failed";
        }
    }
    char sched_status[48];
    if (priority > 0) {
        struct sched_param sp;
        memset(&sp, 0, sizeof(sp));
        sp.sched_priority = (int)priority;
        if (sched_setscheduler(0, SCHED_FIFO, &sp) == 0) {
            snprintf(sched_status, sizeof(sched_status), "ok(%lld)", (long long)priority);
        } else {
            snprintf(sched_status, sizeof(sched_status), "%s", (errno == EPERM) ? "eperm" : "failed");
        }
    } else {
        snprintf(sched_status, sizeof(sched_status), "default");
    }
    char cpu_status[32];
    if (cpu_pin >= 0 && cpu_pin < CPU_SETSIZE) {
        cpu_set_t set;
        CPU_ZERO(&set);
        CPU_SET((int)cpu_pin, &set);
        if (pthread_setaffinity_np(pthread_self(), sizeof(set), &set) == 0) {
            snprintf(cpu_status, sizeof(cpu_status), "%lld", (long long)cpu_pin);
        } else {
            snprintf(cpu_status, sizeof(cpu_status), "failed");
        }
    } else {
        snprintf(cpu_status, sizeof(cpu_status), "any");
    }
    snprintf(buf, sizeof(buf), "linux-rt:sched_fifo=%s,mlock=%s,cpu=%s",
             sched_status, mlock_status, cpu_status);
    *out_info = yaza_rt_v1_text_from_cstr(buf);
    return 1;
#elif defined(__APPLE__)
    (void)mlock_flag;
    (void)cpu_pin;
    int qrc = pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    if (qrc == 0) {
        *out_info = yaza_rt_v1_text_from_cstr("macos-soft-rt:qos=user_interactive,mlock=unsupported");
    } else {
        *out_info = yaza_rt_v1_text_from_cstr("macos-soft-rt:qos=default,mlock=unsupported");
    }
    return 1;
#elif defined(_WIN32)
    (void)mlock_flag;
    (void)cpu_pin;
    (void)SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    *out_info = yaza_rt_v1_text_from_cstr("win32-soft-rt:time_critical");
    return 1;
#else
    (void)mlock_flag;
    (void)cpu_pin;
    *out_info = yaza_rt_v1_text_from_cstr("portable-soft-rt:default");
    return 1;
#endif
}

int64_t yaza_rt_preempt_v1_sleep_until_ns(int64_t target_monotonic_ns) {
    int64_t now = yaza_rt_v1_monotonic_ns();
    if (target_monotonic_ns <= now) return now;
#if defined(__linux__)
    struct timespec ts;
    ts.tv_sec = (time_t)(target_monotonic_ns / 1000000000LL);
    ts.tv_nsec = (long)(target_monotonic_ns % 1000000000LL);
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR) {
    }
    return yaza_rt_v1_monotonic_ns();
#elif defined(__APPLE__)
    while (target_monotonic_ns - now > 200000LL) {
        int64_t sleep_ns = (target_monotonic_ns - now) - 150000LL;
        struct timespec req;
        req.tv_sec = (time_t)(sleep_ns / 1000000000LL);
        req.tv_nsec = (long)(sleep_ns % 1000000000LL);
        (void)nanosleep(&req, NULL);
        now = yaza_rt_v1_monotonic_ns();
    }
    while (now < target_monotonic_ns) {
        now = yaza_rt_v1_monotonic_ns();
    }
    return now;
#elif defined(_WIN32)
    while (target_monotonic_ns - now > 2000000LL) {
        DWORD ms = (DWORD)((target_monotonic_ns - now - 1000000LL) / 1000000LL);
        if (ms > 0) Sleep(ms);
        now = yaza_rt_v1_monotonic_ns();
    }
    while (now < target_monotonic_ns) {
        now = yaza_rt_v1_monotonic_ns();
    }
    return now;
#else
    return yaza_rt_v1_monotonic_ns();
#endif
}
