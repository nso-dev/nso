#define _POSIX_C_SOURCE 200809L
#define LANG_IMPLEMENTATION
#include "bluez.h"
static void wait_op(unsigned seq0){ for(int i=0;i<100;i++){ unsigned s; int r; Bz_Op(NULL,&r,&s,NULL,0); if(s!=seq0){ printf(" result=%d\n",r); return;} struct timespec t={0,50000000}; nanosleep(&t,NULL);} puts(" timeout"); }
static void list(void){ BtDev d[16]; bool miss; int n=Bz_Devices(d,16,&miss); printf("missing=%d n=%d:",miss,n); for(int i=0;i<n;i++) printf(" [%s p%d c%d b%d]",d[i].name,d[i].paired,d[i].connected,d[i].battery); puts(""); }
int main(void){ Bz_Start(); Bz_Scan(true); struct timespec t={0,600000000}; nanosleep(&t,NULL); list();
  BtDev d[16]; int n=Bz_Devices(d,16,NULL); unsigned s; 
  Bz_Op(NULL,NULL,&s,NULL,0); printf("pair %s",d[2].name); Bz_Pair(&d[2]); wait_op(s); list();
  Bz_Op(NULL,NULL,&s,NULL,0); printf("remove %s",d[1].name); Bz_Remove(&d[1]); wait_op(s); list();
  printf("battery snes=%d\n", Bz_Battery("c8:91:43:5e:cc:eb")); (void)n;
  Bz_Scan(false); nanosleep(&t,NULL); Bz_Stop(); puts("stopped"); return 0; }
