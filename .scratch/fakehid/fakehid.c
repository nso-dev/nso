/* Test only: a virtual Bluetooth HID gamepad via /dev/uhid (run as root; nodes chmod'ed for the user).
 * usage: fakehid "<name>" [uniq]   -- reads stdin: b<n>/r/x<v>/y<v> = input report, "d" = UHID_DESTROY, "q" = close fd abruptly and exit */
#include <linux/uhid.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <poll.h>
#include <glob.h>
#include <sys/stat.h>
#include <stdbool.h>
static const unsigned char rd[] = {
    0x05, 0x01, 0x09, 0x05, 0xA1, 0x01,
    0x05, 0x09, 0x19, 0x01, 0x29, 0x10, 0x15, 0x00, 0x25, 0x01,
    0x95, 0x10, 0x75, 0x01, 0x81, 0x02,
    0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x09, 0x32, 0x09, 0x35,
    0x15, 0x00, 0x26, 0xFF, 0x00, 0x75, 0x08, 0x95, 0x04, 0x81, 0x02,
    0xC0
};
/* "mouse": an absolute pointer (X/Y + 3 buttons), like a tablet / VM mouse: EV_ABS but no js node */
static const unsigned char rdMouse[] = {
    0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x09, 0x01, 0xA1, 0x00,
    0x05, 0x09, 0x19, 0x01, 0x29, 0x03, 0x15, 0x00, 0x25, 0x01, 0x95, 0x03, 0x75, 0x01, 0x81, 0x02,
    0x95, 0x01, 0x75, 0x05, 0x81, 0x03,
    0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x15, 0x00, 0x26, 0xFF, 0x7F, 0x75, 0x10, 0x95, 0x02, 0x81, 0x02,
    0xC0, 0xC0
};
static const unsigned char rdN64[] = {
    0x05,0x01,0x09,0x05,0xA1,0x01,0x85,0x03,0x05,0x01,0x15,0x00,0x25,0x07,0x46,0x3B,
    0x01,0x95,0x01,0x75,0x04,0x65,0x14,0x09,0x39,0x81,0x42,0x75,0x01,0x95,0x04,0x81,
    0x01,0x15,0x00,0x26,0xFF,0x00,0x09,0x30,0x09,0x31,0x09,0x32,0x09,0x35,0x95,0x04,
    0x75,0x08,0x81,0x02,0x05,0x02,0x15,0x00,0x26,0xFF,0x00,0x09,0xC4,0x09,0xC5,0x95,
    0x02,0x75,0x08,0x81,0x02,0x05,0x09,0x19,0x01,0x29,0x10,0x15,0x00,0x25,0x01,0x75,
    0x01,0x95,0x10,0x81,0x02,0xC0
};
static int fd;
static bool n64;
static void send_ev(struct uhid_event *ev) { if (write(fd, ev, sizeof *ev) < 0) perror("write uhid"); }
int main(int argc, char **argv) {
    fd = open("/dev/uhid", O_RDWR | O_CLOEXEC);
    if (fd < 0) { perror("uhid"); return 1; }
    struct uhid_event ev = { .type = UHID_CREATE2 };
    snprintf((char *)ev.u.create2.name, sizeof ev.u.create2.name, "%s", argc > 1 ? argv[1] : "Fake HID Pad");
    snprintf((char *)ev.u.create2.uniq, sizeof ev.u.create2.uniq, "%s", argc > 2 ? argv[2] : "02:00:00:00:00:01");
    bool mouse = argc > 3 && !strcmp(argv[3], "mouse");
    n64 = argc > 3 && !strcmp(argv[3], "n64");
    ev.u.create2.rd_size = mouse ? sizeof rdMouse : n64 ? sizeof rdN64 : sizeof rd;
    memcpy(ev.u.create2.rd_data, mouse ? rdMouse : n64 ? rdN64 : rd, ev.u.create2.rd_size);
    ev.u.create2.bus = BUS_BLUETOOTH;
    ev.u.create2.vendor = 0x1234; ev.u.create2.product = mouse ? 0x0002 : 0x0001; ev.u.create2.version = 1;
    send_ev(&ev);
    for (int i = 0; i < 30; i++) {   /* wait for the device to be started, answer GET_REPORT */
        struct pollfd pf = { fd, POLLIN, 0 };
        if (poll(&pf, 1, 100) > 0) {
            struct uhid_event in;
            if (read(fd, &in, sizeof in) > 0) {
                if (in.type == UHID_START) break;
                if (in.type == UHID_GET_REPORT) {
                    struct uhid_event r = { .type = UHID_GET_REPORT_REPLY };
                    r.u.get_report_reply.id = in.u.get_report.id; r.u.get_report_reply.err = 0; r.u.get_report_reply.size = 0;
                    send_ev(&r);
                }
            }
        }
    }
    usleep(500000);
    if (mouse) {   /* only this device's event node readable by the user: a peripheral GLFW can open */
        glob_t g;
        if (glob("/sys/class/input/event*", 0, NULL, &g) == 0) {
            for (size_t k = 0; k < g.gl_pathc; k++) {
                char path[512], nm[256] = "", un[64] = ""; FILE *f;
                snprintf(path, sizeof path, "%s/device/name", g.gl_pathv[k]);
                if ((f = fopen(path, "r"))) { if (!fgets(nm, sizeof nm, f)) nm[0] = 0; fclose(f); }
                snprintf(path, sizeof path, "%s/device/uniq", g.gl_pathv[k]);
                if ((f = fopen(path, "r"))) { if (!fgets(un, sizeof un, f)) un[0] = 0; fclose(f); }
                nm[strcspn(nm, "\n")] = 0; un[strcspn(un, "\n")] = 0;
                if (!strcmp(nm, (char *)ev.u.create2.name) && !strcmp(un, (char *)ev.u.create2.uniq)) {
                    snprintf(path, sizeof path, "/dev/input/%s", strrchr(g.gl_pathv[k], '/') + 1);
                    chmod(path, 0666); printf("readable %s\n", path);
                }
            }
            globfree(&g);
        }
    }
    printf("created\n"); fflush(stdout);
    char line[32];
    while (fgets(line, sizeof line, stdin)) {
        if (line[0] == 'd') { struct uhid_event d = { .type = UHID_DESTROY }; send_ev(&d); printf("destroyed\n"); fflush(stdout); }
        if (n64 && (line[0]=='B'||line[0]=='R'||line[0]=='X'||line[0]=='Y'||line[0]=='Z'||line[0]=='W')) {
            static unsigned char rp[10] = { 3, 0x0f, 128, 128, 128, 128, 0, 0, 0, 0 };
            if (line[0]=='B') { int n=atoi(line+1); if(n>=1&&n<=16) rp[8+(n-1)/8] |= (unsigned char)(1u<<((n-1)%8)); }
            if (line[0]=='R') { rp[8]=rp[9]=0; rp[2]=rp[3]=rp[4]=rp[5]=128; }
            if (line[0]=='X') rp[2]=(unsigned char)atoi(line+1);
            if (line[0]=='Y') rp[3]=(unsigned char)atoi(line+1);
            if (line[0]=='Z') rp[4]=(unsigned char)atoi(line+1);
            if (line[0]=='W') rp[5]=(unsigned char)atoi(line+1);
            struct uhid_event in2 = { .type = UHID_INPUT2 }; in2.u.input2.size=sizeof rp; memcpy(in2.u.input2.data,rp,sizeof rp); send_ev(&in2);
            printf("n64 %02x%02x%02x%02x %02x%02x\n",rp[2],rp[3],rp[8],rp[9],rp[4],rp[5]); fflush(stdout); continue;
        }
        if (line[0] == 'b' || line[0] == 'r' || line[0] == 'x' || line[0] == 'y' || line[0] == 'z' || line[0] == 'w' || line[0] == 'k') {   /* b<n>: press button n (1..16); r: release all; x<v>/y<v>: axis 0/1 = v (0..255) */
            static unsigned char rep[6] = { 0, 0, 128, 128, 128, 128 };
            if (line[0] == 'b') { int n = atoi(line + 1); if (n >= 1 && n <= 16) rep[(n - 1) / 8] |= (unsigned char)(1u << ((n - 1) % 8)); }
            if (line[0] == 'r') { rep[0] = rep[1] = 0; rep[2] = rep[3] = rep[4] = rep[5] = 128; }
            if (line[0] == 'z') rep[4] = (unsigned char)atoi(line + 1);   /* axis 2 (Z) */
            if (line[0] == 'w') rep[5] = (unsigned char)atoi(line + 1);   /* axis 3 (RZ) */
            if (line[0] == 'k') { int n = atoi(line + 1); if (n >= 1 && n <= 16) rep[(n - 1) / 8] |= (unsigned char)(1u << ((n - 1) % 8)); rep[5] = 255; }   /* button n and RZ in one report */
            if (line[0] == 'x') rep[2] = (unsigned char)atoi(line + 1);
            if (line[0] == 'y') rep[3] = (unsigned char)atoi(line + 1);
            struct uhid_event in = { .type = UHID_INPUT2 };
            in.u.input2.size = sizeof rep;
            memcpy(in.u.input2.data, rep, sizeof rep);
            send_ev(&in);
            printf("report %02x%02x %d %d\n", rep[0], rep[1], rep[2], rep[3]); fflush(stdout);
        }
        if (line[0] == 'q') { printf("closing fd\n"); fflush(stdout); close(fd); return 0; }
    }
    return 0;
}
