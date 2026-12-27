#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <time.h>
#include <unistd.h>

#ifndef PR_SET_TIMERSLACK
#define PR_SET_TIMERSLACK 29
#endif
#ifndef INPUT_PROP_DIRECT
#define INPUT_PROP_DIRECT 0x01
#endif

static inline int64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
}

static void sleep_until_ns(int64_t target) {
    int64_t sleep_to = target - 400000LL;
    if (sleep_to > now_ns()) {
        struct timespec ts;
        ts.tv_sec = (time_t)(sleep_to / 1000000000LL);
        ts.tv_nsec = (long)(sleep_to % 1000000000LL);
        while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR) {
            if (now_ns() >= sleep_to) break;
        }
    }
    while (now_ns() < target) {
#if defined(__aarch64__)
        __asm__ volatile("yield" ::: "memory");
#endif
    }
}

static void emit(int fd, uint16_t type, uint16_t code, int32_t val) {
    struct input_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = type;
    ev.code = code;
    ev.value = val;
    if (write(fd, &ev, sizeof(ev)) < 0) {}
}

static void send_down(int fd, int32_t id, int32_t x, int32_t y) {
    emit(fd, EV_ABS, ABS_MT_SLOT, 0);
    emit(fd, EV_ABS, ABS_MT_TRACKING_ID, id);
    emit(fd, EV_ABS, ABS_MT_POSITION_X, x);
    emit(fd, EV_ABS, ABS_MT_POSITION_Y, y);
    emit(fd, EV_KEY, BTN_TOUCH, 1);
    emit(fd, EV_SYN, SYN_REPORT, 0);
}

static void send_up(int fd) {
    emit(fd, EV_ABS, ABS_MT_SLOT, 0);
    emit(fd, EV_ABS, ABS_MT_TRACKING_ID, -1);
    emit(fd, EV_KEY, BTN_TOUCH, 0);
    emit(fd, EV_SYN, SYN_REPORT, 0);
}

int main(int argc, char** argv) {
    double hold_ms = (argc > 1) ? atof(argv[1]) : 37.3;
    double rel_ms  = (argc > 2) ? atof(argv[2]) : 37.3;
    int cycles     = (argc > 3) ? atoi(argv[3]) : 45;
    int delay_sec  = (argc > 4) ? atoi(argv[4]) : 5;

    prctl(PR_SET_TIMERSLACK, 1UL, 0, 0, 0);

    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (fd < 0) {
        perror("open(/dev/uinput)");
        return 1;
    }

    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    ioctl(fd, UI_SET_KEYBIT, BTN_TOUCH);
    ioctl(fd, UI_SET_EVBIT, EV_ABS);
    ioctl(fd, UI_SET_ABSBIT, ABS_MT_SLOT);
    ioctl(fd, UI_SET_ABSBIT, ABS_MT_TRACKING_ID);
    ioctl(fd, UI_SET_ABSBIT, ABS_MT_POSITION_X);
    ioctl(fd, UI_SET_ABSBIT, ABS_MT_POSITION_Y);
    ioctl(fd, UI_SET_PROPBIT, INPUT_PROP_DIRECT);

    struct uinput_user_dev uud;
    memset(&uud, 0, sizeof(uud));
    snprintf(uud.name, UINPUT_MAX_NAME_SIZE, "bmi-wave-tester");
    uud.id.bustype = BUS_VIRTUAL;
    uud.id.vendor  = 0x18d1;
    uud.id.product = 0x4ee7;
    uud.id.version = 1;
    uud.absmin[ABS_MT_SLOT] = 0;
    uud.absmax[ABS_MT_SLOT] = 9;
    uud.absmin[ABS_MT_TRACKING_ID] = 0;
    uud.absmax[ABS_MT_TRACKING_ID] = 65535;
    uud.absmin[ABS_MT_POSITION_X] = 0;
    uud.absmax[ABS_MT_POSITION_X] = 1079;
    uud.absmin[ABS_MT_POSITION_Y] = 0;
    uud.absmax[ABS_MT_POSITION_Y] = 2399;

    if (write(fd, &uud, sizeof(uud)) < 0) {
        perror("write(uinput_user_dev)");
        close(fd);
        return 1;
    }
    if (ioctl(fd, UI_DEV_CREATE) < 0) {
        perror("ioctl(UI_DEV_CREATE)");
        close(fd);
        return 1;
    }

    printf("Virtual touchscreen created. Hold=%.3fms Release=%.3fms Cycles=%d\n", hold_ms, rel_ms, cycles);
    printf("Переключись в GD (волна в пустом уровне) — старт через %d сек...\n", delay_sec);
    fflush(stdout);
    sleep((unsigned int)delay_sec);

    int64_t hold_ns = (int64_t)(hold_ms * 1000000.0);
    int64_t rel_ns  = (int64_t)(rel_ms  * 1000000.0);
    int64_t t = now_ns() + 20000000LL;
    int64_t max_err_ns = 0;
    int64_t sum_err_ns = 0;

    for (int i = 0; i < cycles; ++i) {
        sleep_until_ns(t);
        int64_t e1 = now_ns() - t;
        send_down(fd, i + 1, 540, 1200);
        if (e1 > max_err_ns) max_err_ns = e1;
        sum_err_ns += e1;
        t += hold_ns;

        sleep_until_ns(t);
        int64_t e2 = now_ns() - t;
        send_up(fd);
        if (e2 > max_err_ns) max_err_ns = e2;
        sum_err_ns += e2;
        t += rel_ns;
    }

    usleep(50000);
    ioctl(fd, UI_DEV_DESTROY);
    close(fd);

    printf("Done! %d edges injected | avg_err=%.1f us | max_err=%.1f us\n",
        cycles * 2,
        (double)sum_err_ns / (double)(cycles * 2) / 1000.0,
        (double)max_err_ns / 1000.0);
    return 0;
}
