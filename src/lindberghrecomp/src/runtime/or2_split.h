/* Local two-cabinet transport for Jennifer_VGA. One 0x4e0-byte frame per station. */
typedef struct {float offset[3],pitch,yaw,zoom,ev,blur,focus;int hud;} Viewfinder;
static int photoPass;
static int pauseAlpha; /* the game still counts on its alpha test when the pit stop opened */
static void studioGrab(void);
enum {PACKET_BYTES=0x4e0, VS_SAMPLES=120*75};
typedef struct {
 volatile LONG count;
 unsigned us[VS_SAMPLES];
} SeatTimings;
static Uint64 seatPrevious;
static void flowReset(void);
typedef struct {
 volatile LONG seq[2],keys[2],quit,pause,startAt,retry[2],racing[2];
 volatile LONG styles,station,onAir;
 volatile LONG rescue,connected;
 volatile LONG mix,rumble,tuning;
 DWORD pid[2];
 unsigned char data[2][2][PACKET_BYTES];
 volatile LONG advanced;
 /* QPC is shared across processes. Publish before the packet event so
    both cabinets finish the frame against the same deadline. */
 Uint64 nextTick[2];
 volatile LONG details,rate,readyAt[2],resetStats;
 SeatTimings timings[2];
 volatile LONG camera,photoOp,photoResult;
 Viewfinder request;
} LocalPair;
static LocalPair *pair;
int split_id,split_vertical,split_keyboard;
static LONG serial;
static Uint64 splitTick;
static HANDLE peer,posted[2];
static void split_wait_peer(void){
 int j=2-split_id;
 if(!peer&&pair->pid[j])peer=OpenProcess(SYNCHRONIZE,FALSE,pair->pid[j]);
 if(pair->quit||(peer&&WaitForSingleObject(peer,0)==WAIT_OBJECT_0))exit(0);
}
static void syncDrive(void),stop_motors(void),peerDevices(void);
static void remoteStudio(int close);
static void split_hold(void){
 if(!pair->pause||pair->pause==split_id)return;
 stop_motors();host_guest_clock_pause(1);segaapi_pause_output(1);host_audio_pause_devices(1);
 while(pair->pause){split_wait_peer();SDL_PumpEvents();peerDevices();if(pair->photoOp)remoteStudio(0);else Sleep(6);}
 remoteStudio(1);peerDevices();syncDrive();seatPrevious=0;flowReset();
 SDL_FlushEvent(SDL_CONTROLLERBUTTONDOWN);
 host_audio_pause_devices(0);segaapi_pause_output(0);host_guest_clock_pause(0);
}
static void split_close(void){if(pair)InterlockedExchange(&pair->quit,1);}
static void split_open(void){
 const char *name=getenv("OR2_PAIR"),*id=getenv("OR2_SEAT");
 if(!name||!id||strncmp(name,"Local\\OR2Pair_",14))return;
 split_vertical=getenv("OR2_VERTICAL")!=NULL;split_keyboard=getenv("OR2_KEYBOARD")!=NULL;
 split_id=atoi(id);if(split_id!=1&&split_id!=2)exit(21);
 HANDLE file=CreateFileMappingA(INVALID_HANDLE_VALUE,NULL,PAGE_READWRITE,0,sizeof(LocalPair),name);
 pair=file?MapViewOfFile(file,FILE_MAP_ALL_ACCESS,0,0,sizeof(LocalPair)):NULL;
 if(!pair)exit(22);
 for(int i=0;i<2;i++){
   char eventName[128];snprintf(eventName,sizeof eventName,"%s_frame%d",name,i);
   posted[i]=CreateEventA(NULL,FALSE,FALSE,eventName);
   if(!posted[i])exit(22);
 }
 pair->pid[split_id-1]=GetCurrentProcessId();atexit(split_close);
 fprintf(stderr,"[pair] seat %d\n",split_id);
}
void split_link_init(void){
 if(!split_id)return;
 wr32(GVA(0x826aa08),2);wr32(GVA(0x826aa0c),split_id);wr32(GVA(0x826aa10),1);
 wr32(GVA(0x826aa14),1);wr32(GVA(0x826aa20),split_id-1);
 static uint32_t mem;
 if(!mem)mem=H2G(guest_alloc(PACKET_BYTES*6,16));
 memset(G2H(mem),0,PACKET_BYTES*6);
 wr32(GVA(0x86707a0),mem);wr32(GVA(0x86707a4),mem+5*PACKET_BYTES);wr32(GVA(0x8670c20),PACKET_BYTES);
 fprintf(stderr,"[pair] init\n");
}
void split_tx(void){
 int i=split_id-1,j=1-i;
 LONG n=++serial;
 if(i==0)pair->nextTick[n&1]=splitTick;
 uint32_t rx=rd32(GVA(0x86707a0)),tx=rd32(GVA(0x86707a4));
 memcpy(pair->data[i][n&1],G2H(tx),PACKET_BYTES);
 InterlockedExchange(&pair->seq[i],n);SetEvent(posted[i]);
 ULONGLONG start=GetTickCount64();
 while(InterlockedCompareExchange(&pair->seq[j],0,0)<n){
   split_wait_peer();
   if(pair->pause){split_hold();start=GetTickCount64();}
   if(GetTickCount64()-start>45000){fprintf(stderr,"[pair] timeout %ld\n",n);exit(23);}
   WaitForSingleObject(posted[j],10);
 }
 if(i==1)splitTick=pair->nextTick[n&1];
 for(int k=0;k<2;k++)memcpy(G2H(rx+k*PACKET_BYTES),pair->data[k][n&1],PACKET_BYTES);
 memcpy(G2H(rx+4*PACKET_BYTES),G2H(tx),PACKET_BYTES);
}
static void split_log(void){
 if(!pair)return;
 split_wait_peer();split_hold();
 if(!getenv("LINDBERGH_HIDDEN")&&g_frame%15==0){
   static int top=-1;
   volatile LONG styles;
 DWORD pid=0;GetWindowThreadProcessId(GetForegroundWindow(),&pid);
   int active=pid&&(pid==pair->pid[0]||pid==pair->pid[1]);
   if(active!=top){SDL_SetWindowAlwaysOnTop(g_win.win,active?SDL_TRUE:SDL_FALSE);top=active;}
 }
 static int last=-1;int mode=rd32(GVA(0x8303cf4));
 if(mode!=last||g_frame%150==0){
   fprintf(stderr,"[vs] f%u seq%ld mode%d init%d active%d err%d nodes%d slot%d spd%.1f\n",g_frame,serial,mode,rd32(GVA(0x870b990)),rd8(GVA(0x870b505)),rd8(GVA(0x870b500)),rd8(GVA(0x870b507)),rd8(GVA(0x870cf90)),rdss(GVA(0x827a150)));last=mode;
 }
}
