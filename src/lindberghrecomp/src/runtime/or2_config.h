/* OutRun settings. UI works on draft, commit on Apply. */
enum { PAD_PREV=8, PAD_NEXT, PAD_COUNT };
typedef struct {
 int resolution,bloom,sun,aa,af,stick,dead;
 int keys[9],pad[PAD_COUNT];
 int force,vibration,shared,crt,intensity;
 int reflect;
 int freeplay,level,bonus,region,autoskip,sensitivity,ramp,display,music,motor,effects;
 int advanced[4]; /* SSR, light-space depth, TAA, scRGB */
 int refresh; /* 0 = original, 1 = interpolated race display */
 int style,fx[12]; /* 10: car shadow opacity, 11: edge softness */
 int voices,haptic[5]; /* gear, drift, impact, surface, triggers */
 int detail[5]; /* draw range, LOD, depth precision, cutout AA, particles */
 int lens[3];
 int chrono[3]; /* retain PB, ghost opacity, split notices */
} ORSettings;
enum {HOME,VIDEO,KEYS,PAD,QUIT_GAME,RELOAD,FEEDBACK,TUBE,RADIO,ARCADE,MIXER,RECORDS,COAST,ADVANCED,PERFORMANCE,DETAIL,RESCUE,LENS,TIME_TRIAL};
static const int widths[]={1280,1600,1920,2560,3200,3840,2560,3440,3840,3840,5120};
static const int heights[]={720,900,1080,1440,1800,2160,1080,1440,1600,1080,1440};
enum {RES_COUNT=sizeof widths/sizeof *widths};
int or2_cube=512;
static int activeReflection;


static const ORSettings defaults={5,10,10,1,4,0,14,
 {SDL_SCANCODE_LEFT,SDL_SCANCODE_RIGHT,SDL_SCANCODE_UP,SDL_SCANCODE_DOWN,SDL_SCANCODE_C,SDL_SCANCODE_RETURN,SDL_SCANCODE_Z,SDL_SCANCODE_X,SDL_SCANCODE_V},
 {32,33,SDL_CONTROLLER_BUTTON_BACK,SDL_CONTROLLER_BUTTON_START,SDL_CONTROLLER_BUTTON_Y,SDL_CONTROLLER_BUTTON_A,SDL_CONTROLLER_BUTTON_DPAD_UP,SDL_CONTROLLER_BUTTON_DPAD_DOWN,
  SDL_CONTROLLER_BUTTON_LEFTSHOULDER,SDL_CONTROLLER_BUTTON_RIGHTSHOULDER},6,7,0,0,10,2, 1,2,0,1,1,100,10,0,100,100,100,{0,0,0,0},0,2,{2,2,2,2,2,1,2,2,2,2,2,2},100,{7,6,9,5,5},{0,0,0,0,0},{0,0,0},{1,6,1}};
static void coastPreset(ORSettings *v,int p){
 static const int values[4][12]={{0,0,0,0,0,0,0,0,0,0,2,0},{1,1,1,1,0,1,1,1,1,1,2,1},{2,2,2,2,2,1,2,2,2,2,2,2},{2,2,2,2,3,1,2,3,2,2,2,2}};
 v->style=p;memcpy(v->fx,values[p],sizeof v->fx);
}
static int coastValid(const ORSettings *v){
 if((unsigned)v->style>3)return 0;
 for(int i=0;i<12;i++)if((unsigned)v->fx[i]>(i==5?1:3))return 0;
 return 1;
}
static ORSettings current,draft;
// Preserve older INI files. The race renderer prioritizes temporal, then SMAA,
// then the output FXAA pass. Keep the two settings pages in sync.
static int raceAA(const ORSettings *o){
 return o->advanced[2]?2+o->advanced[2]:o->fx[5]?2:o->aa;
}
static const wchar_t *aaName(const ORSettings *o){
 static const wchar_t *names[]={L"Off",L"FXAA",L"SMAA 1x",L"TAA Light",L"TAA Balanced",L"TAA Strong"};
 return names[raceAA(o)];
}
static void selectAA(int mode){
 draft.advanced[2]=mode>2?mode-2:0;
 draft.fx[5]=mode>=2;
 draft.aa=mode!=0;
}
static int page,row,orListen,activeRes,saveError;
int arcade_free,arcade_level;
static int bootRegion,bootDisplay;
int arcade_timer(int ticks){
 if(ticks<=0||!current.bonus)return ticks;
 int t=ticks+current.bonus*60;
 return t<600?600:t;
}
static int pending(void){return arcade_free!=current.freeplay||bootRegion!=current.region||bootDisplay!=current.display||activeRes!=current.resolution||activeReflection!=current.reflect;}
static char cfg[MAX_PATH+80];
int or2_w=3840,or2_h=2160,or2_display_w=3840,or2_display_h=2160,or2_af=16;
float or2_bloom=1,or2_sun=1;
static int valid_settings(const ORSettings *o){
 for(int i=0;i<4;i++)if((unsigned)o->advanced[i]>3)return 0;
 for(int i=0;i<5;i++)if((unsigned)o->haptic[i]>10)return 0;
 if((unsigned)o->voices>100)return 0;
 if(!coastValid(o))return 0;
 if((unsigned)o->freeplay>1||(unsigned)o->level>4||o->bonus< -15||o->bonus>30||o->bonus%5||
    (unsigned)o->region>2||(unsigned)o->autoskip>1||o->sensitivity<50||o->sensitivity>150||
    (unsigned)o->ramp>20||(unsigned)o->display>2||(unsigned)o->music>100||
    (unsigned)o->motor>100||(unsigned)o->effects>100)return 0;
 if((unsigned)o->resolution>=RES_COUNT||(unsigned)o->reflect>2||(unsigned)o->bloom>15||(unsigned)o->sun>15||
    (unsigned)o->aa>1||(unsigned)o->af>4||(unsigned)o->stick>1||(unsigned)o->dead>40)return 0;
 if((unsigned)o->force>10||(unsigned)o->vibration>10||(unsigned)o->shared>1||
    (unsigned)o->crt>5||(unsigned)o->intensity>10)return 0;
 for(int i=0;i<9;i++){
   if(o->keys[i]<1||o->keys[i]>=SDL_NUM_SCANCODES||o->keys[i]==SDL_SCANCODE_ESCAPE)return 0;
   for(int j=0;j<i;j++)if(o->keys[j]==o->keys[i])return 0;
 }
 for(int i=0;i<PAD_COUNT;i++){
   if((unsigned)o->pad[i]>=SDL_CONTROLLER_BUTTON_MAX && !(i!=4 && (o->pad[i]==32||o->pad[i]==33)))return 0;
   for(int j=0;j<i;j++)if(o->pad[j]==o->pad[i])return 0;
 }
 return 1;
}
static void or2_params(void){
 extern void or2_mix_levels(int,int,int,int);
 or2_mix_levels(split_id==2?0:current.music,split_id?current.motor*7/10:current.motor,split_id?current.effects/2:current.effects,split_id?current.voices/2:current.voices);
 fprintf(stderr,"[arcade] free %d level %d seconds %+d region %d auto %d stick %d keyboard %d display %d mix %d/%d/%d\n",
 current.freeplay,current.level,current.bonus,current.region,current.autoskip,current.sensitivity,current.ramp,current.display,current.music,current.motor,current.effects);
 or2_bloom=current.bloom*.1f;or2_sun=current.sun*.1f;or2_af=1<<current.af;
 fprintf(stderr,"[or2-settings] internal %dx%d next %d bloom %.1f sun %.1f FXAA %d AF %d stick %d dead %d gas key %d pad gas %d\n",or2_w,or2_h,widths[current.resolution],or2_bloom,or2_sun,current.aa,or2_af,current.stick,current.dead,current.keys[2],current.pad[0]);
}
static void radioScan(void);
static int portable_profile_invalid;
void or2_load(void){
 char exe[MAX_PATH+1]={0};GetModuleFileNameA(NULL,exe,MAX_PATH);
 char *last=strrchr(exe,'\\');if(last)*last=0;
 snprintf(cfg,sizeof cfg,"%s\\..\\%s",exe,getenv("OR2_PROBE")&&getenv("OR2_QA_CFG")?"qaMenu\\test.ini":"OutRun.ini");
 split_open();radioScan();current=defaults;
 FILE *f=fopen(cfg,"r");
 portable_profile_invalid=!f;
 if(f){
   ORSettings o=defaults;
   int ok=fscanf(f,"[OutRun]\nresolution=%d\nbloom=%d\nsun=%d\nfxaa=%d\naf=%d\nstick=%d\ndeadzone=%d\nkeyboard=",
      &o.resolution,&o.bloom,&o.sun,&o.aa,&o.af,&o.stick,&o.dead)==7;
   for(int i=0;i<9;i++)ok&=fscanf(f,"%d",&o.keys[i])==1;
   for(int i=0;i<8;i++)ok&=fscanf(f,i?"%d":"\ncontroller=%d",&o.pad[i])==1;
   int songsRead=fscanf(f,"%d%d",&o.pad[PAD_PREV],&o.pad[PAD_NEXT]);
   if(songsRead==1)ok=0;
   if(songsRead<=0){
     /* Old profiles may already use either shoulder. Preserve every binding. */
     const int spare[]={SDL_CONTROLLER_BUTTON_X,SDL_CONTROLLER_BUTTON_LEFTSTICK,
       SDL_CONTROLLER_BUTTON_RIGHTSTICK,SDL_CONTROLLER_BUTTON_DPAD_LEFT,
       SDL_CONTROLLER_BUTTON_DPAD_RIGHT,SDL_CONTROLLER_BUTTON_A,SDL_CONTROLLER_BUTTON_Y,
       SDL_CONTROLLER_BUTTON_DPAD_UP,SDL_CONTROLLER_BUTTON_DPAD_DOWN,SDL_CONTROLLER_BUTTON_BACK};
     for(int i=PAD_PREV;i<PAD_COUNT;i++){
       for(unsigned k=0;k<sizeof spare/sizeof *spare;k++){
         int used=0;for(int j=0;j<PAD_COUNT;j++)if(i!=j&&o.pad[i]==o.pad[j])used=1;
         if(!used)break;
         o.pad[i]=spare[k];
       }
     }
   }
   int extra=fscanf(f,"\nforce=%d\nvibration=%d\nshared=%d\ncrt=%d\nintensity=%d",&o.force,&o.vibration,&o.shared,&o.crt,&o.intensity);
   if(extra!=EOF && extra!=5)ok=0;
   /* Accept the removed HUD line from older profiles. */
   int dx=fscanf(f,"\nreflections=%d",&o.reflect);
   if(dx==0)dx=fscanf(f,"hud=%*d\nreflections=%d",&o.reflect);
   if(dx!=EOF && dx!=1)ok=0;
   int arcade=fscanf(f,"\n[Arcade]\nfreeplay=%d\nlevel=%d\nbonus=%d\nregion=%d\nautoskip=%d\nsensitivity=%d\nramp=%d\ndisplay=%d\nmusic=%d\nmotor=%d\neffects=%d",&o.freeplay,&o.level,&o.bonus,&o.region,&o.autoskip,&o.sensitivity,&o.ramp,&o.display,&o.music,&o.motor,&o.effects);
   if(arcade!=EOF&&arcade!=11)ok=0;
   o.voices=o.effects; /* old mixer used the same slider for both */
   char line[160];
   while(fgets(line,sizeof line,f)){
    int hz;if(sscanf(line,"frame_rate=%d",&hz)==1){o.refresh=hz==120;continue;}
    ORSettings t=o;
    if(sscanf(line,"drive_audio=%d %d %d %d %d %d",&t.voices,t.haptic,t.haptic+1,t.haptic+2,t.haptic+3,t.haptic+4)==6){
     if(valid_settings(&t))o=t;
     continue;
    }
    int *d=t.detail;
    if(sscanf(line,"chrono=%d %d %d",t.chrono,t.chrono+1,t.chrono+2)==3){
     if((unsigned)t.chrono[0]<2&&(unsigned)t.chrono[1]<=10&&(unsigned)t.chrono[2]<2)o=t;continue;
    }
    if(sscanf(line,"camera=%d %d %d",t.lens,t.lens+1,t.lens+2)==3){
     if((unsigned)t.lens[0]<=10&&(unsigned)t.lens[1]<=10&&(unsigned)t.lens[2]<=10)o=t;continue;
    }
    if(sscanf(line,"scene_detail=%d %d %d %d %d",d,d+1,d+2,d+3,d+4)==5){
     int valid=1;for(int j=0;j<5;j++)if((unsigned)d[j]>2)valid=0;
     if(valid)o=t;continue;
    }
    int *a=t.advanced;
    if(sscanf(line,"advanced=%d %d %d %d",a,a+1,a+2,a+3)==4){
      if((unsigned)(a[0]|a[1]|a[2]|a[3])<=3)o=t;
      continue;
    }
    int count=sscanf(line,"coast=%d %d %d %d %d %d %d %d %d %d %d %d %d",&t.style,t.fx,t.fx+1,t.fx+2,t.fx+3,t.fx+4,t.fx+5,t.fx+6,t.fx+7,t.fx+8,t.fx+9,t.fx+10,t.fx+11);
    if(count==9&&(unsigned)t.style<4)t.fx[8]=t.fx[9]=t.style>1?2:t.style;
    if(count==9||count==11){t.fx[10]=2;t.fx[11]=t.fx[8];}
    if((count==9||count==11||count==13)&&coastValid(&t))o=t;
   }
   fclose(f);if(ok&&valid_settings(&o))current=o;else {
     portable_profile_invalid=1;
     fprintf(stderr,"[or2-settings] invalid profile, using defaults\n");
   }
 }
#ifdef OR2_PORT
 {const char *e=getenv("OR2_FREE_PLAY");              /* a launcher's choice goes before the saved one */
  if(e&&*e)current.freeplay=*e!='0';
  if((e=getenv("OR2_DIFFICULTY"))&&*e>='0'&&*e<='4')current.level=*e-'0';}
#endif
 arcade_free=current.freeplay;arcade_level=current.level;bootRegion=current.region;bootDisplay=current.display;
 char code[2]={(char)('0'+bootRegion),0};
 _putenv_s("LINDBERGH_REGION",code);_putenv_s("LINDBERGH_COUNTRY",code);
 activeRes=current.resolution;or2_w=widths[activeRes];or2_h=heights[activeRes];activeReflection=current.reflect;or2_cube=128<<activeReflection;if(split_id){arcade_free=1;activeRes=getenv("OR2_PROBE")&&!getenv("OR2_FULL")?0:9;or2_w=widths[activeRes];or2_h=heights[activeRes];if(split_vertical){or2_w=1920;or2_h=2160;}}
#ifdef OR2_PORT
 {const char *size=getenv("OR2_SIZE");int w=0,h=0;     /* a 4:3 screen's own size, with LINDBERGH_WIDE=0 */
  if(size&&sscanf(size,"%dx%d",&w,&h)==2&&w>=320&&h>=240){or2_w=w;or2_h=h;}}
#endif
 or2_params();
}
static int commit_settings(void){
 char temp[sizeof cfg+24];snprintf(temp,sizeof temp,"%s.%lu.tmp",cfg,GetCurrentProcessId());
 if(!valid_settings(&draft))return 0;
 FILE *f=fopen(temp,"w");if(!f)return 0;
 fprintf(f,"[OutRun]\nresolution=%d\nbloom=%d\nsun=%d\nfxaa=%d\naf=%d\nstick=%d\ndeadzone=%d\nkeyboard=",
 draft.resolution,draft.bloom,draft.sun,draft.aa,draft.af,draft.stick,draft.dead);
 for(int i=0;i<9;i++)fprintf(f,"%d ",draft.keys[i]);
 fprintf(f,"\ncontroller=");
 for(int i=0;i<PAD_COUNT;i++)fprintf(f,"%d ",draft.pad[i]);
 fprintf(f,"\nforce=%d\nvibration=%d\nshared=%d\ncrt=%d\nintensity=%d\n",draft.force,draft.vibration,draft.shared,draft.crt,draft.intensity);
 fprintf(f,"reflections=%d\n",draft.reflect);
 fprintf(f,"\n[Arcade]\nfreeplay=%d\nlevel=%d\nbonus=%d\nregion=%d\nautoskip=%d\nsensitivity=%d\nramp=%d\ndisplay=%d\nmusic=%d\nmotor=%d\neffects=%d\n",draft.freeplay,draft.level,draft.bonus,draft.region,draft.autoskip,draft.sensitivity,draft.ramp,draft.display,draft.music,draft.motor,draft.effects);
 fprintf(f,"\n[Deluxe]\ncoast=%d",draft.style);for(int i=0;i<12;i++)fprintf(f," %d",draft.fx[i]);fprintf(f,"\n");
 fprintf(f,"advanced=%d %d %d %d\n",draft.advanced[0],draft.advanced[1],draft.advanced[2],draft.advanced[3]);
 fprintf(f,"chrono=%d %d %d\n",draft.chrono[0],draft.chrono[1],draft.chrono[2]);
 fprintf(f,"camera=%d %d %d\n",draft.lens[0],draft.lens[1],draft.lens[2]);
 fprintf(f,"scene_detail=%d %d %d %d %d\n",draft.detail[0],draft.detail[1],draft.detail[2],draft.detail[3],draft.detail[4]);
 fprintf(f,"drive_audio=%d %d %d %d %d %d\n",draft.voices,draft.haptic[0],draft.haptic[1],draft.haptic[2],draft.haptic[3],draft.haptic[4]);
 fprintf(f,"frame_rate=%d\n",draft.refresh?120:60);
 int ok=!ferror(f);if(fclose(f)!=0)ok=0;
 if(!ok||!MoveFileExA(temp,cfg,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){DeleteFileA(temp);return 0;}
 current=draft;or2_params();
 if(pair){
  LONG h=current.force|(current.vibration<<4);
  for(int j=0;j<5;j++)h|=current.haptic[j]<<(8+j*4);
  InterlockedExchange(&pair->rumble,h);
  InterlockedExchange(&pair->mix,current.music|(current.motor<<7)|(current.effects<<14)|(current.voices<<21));
  InterlockedExchange(&pair->tuning,0x10000|current.sensitivity|(current.ramp<<8));
  LONG details=0x400;for(int i=0;i<5;i++)details|=current.detail[i]<<(2*i);
  InterlockedExchange(&pair->camera,4096|current.lens[0]|(current.lens[1]<<4)|(current.lens[2]<<8));
  InterlockedExchange(&pair->details,details);
  InterlockedExchange(&pair->rate,current.refresh?120:60);
  InterlockedIncrement(&pair->resetStats);
  LONG v=4|current.style;for(int i=0;i<12;i++)v|=current.fx[i]<<(3+i*2);LONG a=current.aa<<8;for(int i=0;i<4;i++)a|=current.advanced[i]<<(2*i);InterlockedExchange(&pair->advanced,a);InterlockedExchange(&pair->styles,v);}
 return 1;
}
static void syncDrive(void){
 if(!pair||!pair->tuning)return;
 LONG h=pair->rumble,m=pair->mix;
 if(pair->camera)for(int j=0;j<3;j++)current.lens[j]=(pair->camera>>(4*j))&15;
 current.force=h&15;current.vibration=(h>>4)&15;
 for(int j=0;j<5;j++)current.haptic[j]=(h>>(8+j*4))&15;
 current.music=m&127;current.motor=(m>>7)&127;current.effects=(m>>14)&127;current.voices=(m>>21)&127;
 current.sensitivity=pair->tuning&255;current.ramp=(pair->tuning>>8)&255;
 or2_params();
}
static int pedal(SDL_GameController *p,int i){
 if(!p)return 0;
 int v=current.pad[i];
 if(v>=32)return SDL_GameControllerGetAxis(p,v==32?SDL_CONTROLLER_AXIS_TRIGGERRIGHT:SDL_CONTROLLER_AXIS_TRIGGERLEFT);
 return SDL_GameControllerGetButton(p,v)?32767:0;
}


/* Seed a portable install using the native parser, defaults and atomic writer.
   Negative arguments preserve existing graphics settings during migration. */
int portable_check_profile(void){return portable_profile_invalid?4:0;}
int portable_configure(int style,int resolution,int hz){
 if(portable_profile_invalid&&GetFileAttributesA(cfg)!=INVALID_FILE_ATTRIBUTES)return 4;
 if(style< -1||style>3||resolution< -1||resolution>=RES_COUNT||(hz!=-1&&hz!=60&&hz!=120))return 2;
 draft=current;
 if(style>=0)coastPreset(&draft,style);
 if(resolution>=0)draft.resolution=resolution;
 if(hz>0)draft.refresh=hz==120;
 return commit_settings()?0:3;
}
