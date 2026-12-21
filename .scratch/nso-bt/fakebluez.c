/* fake BlueZ on a private bus, for screenshots and worker tests (not part of NSO) */
#define _POSIX_C_SOURCE 200809L
#define LANG_IMPLEMENTATION
#include "dbus.h"
typedef struct { const char *mac, *name, *icon; uint32_t cls; bool paired, connected, gone; int bat; } D;
static D devs[] = {
    { "C8:91:43:5E:CC:EB", "SNES Controller", "input-gaming", 0x508, true, true, false, 40 },
    { "E4:17:D8:9D:E2:06", "N64 Controller", NULL, 0x2508, true, false, false, -1 },
    { "E4:17:D8:9D:7F:79", "8BitDo N64 Modkit", "input-gaming", 0x508, false, false, false, -1 },
    { "C0:B2:2F:82:DF:DA", "AirPods", "audio-headphones", 0x240418, true, false, false, -1 },
};
#define ND 4
static void path(char *o, const char *mac){ sprintf(o,"/org/bluez/hci0/dev_"); for(const char*p=mac;*p;p++) { char c=*p==':'?'_':*p; size_t l=strlen(o); o[l]=c; o[l+1]=0; } }
static void PS(DbusW*w,const char*k,const char*t,const char*v){Dbus_WPad(w,8);Dbus_WStr(w,k);Dbus_WSig(w,t);Dbus_WStr(w,v);}
static void PU(DbusW*w,const char*k,const char*t,uint32_t v){Dbus_WPad(w,8);Dbus_WStr(w,k);Dbus_WSig(w,t);Dbus_WU32(w,v);}
static void Objects(DbusW *w){
    DbusArr top=Dbus_WArrayBegin(w,8);
    Dbus_WPad(w,8); Dbus_WStr(w,"/org/bluez/hci0");
    { DbusArr ifs=Dbus_WArrayBegin(w,8); Dbus_WPad(w,8); Dbus_WStr(w,"org.bluez.Adapter1");
      DbusArr p=Dbus_WArrayBegin(w,8); PU(w,"Powered","b",1); Dbus_WArrayEnd(w,p); Dbus_WArrayEnd(w,ifs); }
    for(int i=0;i<ND;i++){ char pa[96]; if(devs[i].gone) continue; path(pa,devs[i].mac);
        Dbus_WPad(w,8); Dbus_WStr(w,pa); DbusArr ifs=Dbus_WArrayBegin(w,8);
        Dbus_WPad(w,8); Dbus_WStr(w,"org.bluez.Device1"); DbusArr p=Dbus_WArrayBegin(w,8);
        PS(w,"Address","s",devs[i].mac); PS(w,"Name","s",devs[i].name); if(devs[i].icon) PS(w,"Icon","s",devs[i].icon);
        PU(w,"Class","u",devs[i].cls); PU(w,"Paired","b",devs[i].paired); PU(w,"Trusted","b",devs[i].paired);
        PU(w,"Connected","b",devs[i].connected); PS(w,"Adapter","o","/org/bluez/hci0"); Dbus_WArrayEnd(w,p);
        if(devs[i].bat>=0){ Dbus_WPad(w,8); Dbus_WStr(w,"org.bluez.Battery1"); DbusArr b=Dbus_WArrayBegin(w,8);
            Dbus_WPad(w,8); Dbus_WStr(w,"Percentage"); Dbus_WSig(w,"y"); Dbus_WByte(w,(uint8_t)devs[i].bat); Dbus_WArrayEnd(w,b); }
        Dbus_WArrayEnd(w,ifs); }
    Dbus_WArrayEnd(w,top);
}
static D *byPath(const char *p){ for(int i=0;i<ND;i++){ char pa[96]; path(pa,devs[i].mac); if(!devs[i].gone && p && !strcmp(pa,p)) return &devs[i]; } return NULL; }
int main(int argc,char**argv){
    DbusConn c; if(argc<2||!Dbus_Open(&c,argv[1])){fprintf(stderr,"fake: no bus\n");return 1;}
    DbusW w={0}; Dbus_WStr(&w,"org.bluez"); Dbus_WU32(&w,4); DbusMsg r;
    unsigned char *b=Dbus_Call(&c,"org.freedesktop.DBus","/org/freedesktop/DBus","org.freedesktop.DBus","RequestName","su",&w,3000,NULL,NULL,NULL,&r); free(b); Dbus_WFree(&w);
    fprintf(stderr,"fake: ready %s\n",c.name);
    for(;;){ size_t len; unsigned char *m=Dbus_Recv(&c,1000,&len); DbusMsg q; if(!m){ if(len==SIZE_MAX) break; continue; }
        if(Dbus_Parse(m,len,&q) && q.type==DBUS_CALL){
            fprintf(stderr,"fake: %s %s.%s\n",q.path,q.iface?q.iface:"",q.member);
            if(Dbus_Is(q.member,"GetManagedObjects")){ DbusW o={0}; Objects(&o); Dbus_Reply(&c,&q,NULL,"a{oa{sa{sv}}}",&o); Dbus_WFree(&o); }
            else if(Dbus_Is(q.member,"RemoveDevice")){ const char*s=q.sig; DbusVal v; Dbus_RValue(&q.body,&s,&v,0); D*d=byPath(v.s); if(d){d->gone=true; Dbus_Reply(&c,&q,NULL,NULL,NULL);} else Dbus_Reply(&c,&q,"org.bluez.Error.DoesNotExist",NULL,NULL); }
            else if(Dbus_Is(q.member,"Disconnect")){ D*d=byPath(q.path); if(d) d->connected=false; Dbus_Reply(&c,&q,NULL,NULL,NULL); }
            else if(Dbus_Is(q.member,"Pair")){ D*d=byPath(q.path); if(d) d->paired=true; Dbus_Reply(&c,&q,NULL,NULL,NULL); }
            else if(Dbus_Is(q.member,"Connect")){ D*d=byPath(q.path); if(d) d->connected=true; Dbus_Reply(&c,&q,NULL,NULL,NULL); }
            else Dbus_Reply(&c,&q,NULL,NULL,NULL);
        }
        free(m); }
    return 0;
}
