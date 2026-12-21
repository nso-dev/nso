/* Test only: a virtual gamepad via /dev/uinput. usage: fakepad "<name>" [seconds] */
#include <linux/uinput.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
static void emit(int fd, int type, int code, int val) {
    struct input_event ev = {0};
    ev.type = type; ev.code = code; ev.value = val;
    if (write(fd, &ev, sizeof ev) != sizeof ev) perror("write");
}
int main(int argc, char **argv) {
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (fd < 0) { perror("uinput"); return 1; }
    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    for (int b = BTN_SOUTH; b <= BTN_THUMBR; b++) ioctl(fd, UI_SET_KEYBIT, b);
    ioctl(fd, UI_SET_EVBIT, EV_ABS);
    ioctl(fd, UI_SET_ABSBIT, ABS_X);
    ioctl(fd, UI_SET_ABSBIT, ABS_Y);
    ioctl(fd, UI_SET_ABSBIT, ABS_HAT0X);
    ioctl(fd, UI_SET_ABSBIT, ABS_HAT0Y);
    struct uinput_setup us = {0};
    us.id.bustype = BUS_USB;
    us.id.vendor = 0x1234; us.id.product = (unsigned short)(argc > 3 ? atoi(argv[3]) : 0x0001); us.id.version = 1;
    snprintf(us.name, sizeof us.name, "%s", argc > 1 ? argv[1] : "Fake Pad");
    ioctl(fd, UI_DEV_SETUP, &us);
    struct uinput_abs_setup a = {0};
    a.code = ABS_X; a.absinfo.minimum = -32767; a.absinfo.maximum = 32767; ioctl(fd, UI_ABS_SETUP, &a);
    a.code = ABS_Y; ioctl(fd, UI_ABS_SETUP, &a);
    a.code = ABS_HAT0X; a.absinfo.minimum = -1; a.absinfo.maximum = 1; ioctl(fd, UI_ABS_SETUP, &a);
    a.code = ABS_HAT0Y; ioctl(fd, UI_ABS_SETUP, &a);
    if (ioctl(fd, UI_DEV_CREATE) < 0) { perror("create"); return 1; }
    printf("created %s\n", us.name); fflush(stdout);
    if (argc > 4 && atoi(argv[4]) > 0) {   /* press a button after N seconds */
        sleep(atoi(argv[4]));
        emit(fd, EV_KEY, BTN_EAST, 1); emit(fd, EV_SYN, SYN_REPORT, 0);
        usleep(150000);
        emit(fd, EV_KEY, BTN_EAST, 0); emit(fd, EV_SYN, SYN_REPORT, 0);
        printf("pressed\n"); fflush(stdout);
    }
    sleep(argc > 2 ? atoi(argv[2]) : 60);
    ioctl(fd, UI_DEV_DESTROY);
    close(fd);
    return 0;
}
