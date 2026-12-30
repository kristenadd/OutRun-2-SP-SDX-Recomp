/* Keep surviving SDL instance IDs in place. Prefer stable device identity
   on reconnect. Both windows track the slots, only their owner raises
   a disconnect, so a delayed peer event cannot re-arm a confirmed pad. */
static char reservation[2][640];
static LONG singleLost;
static LONG lostPads(void){return pair?pair->rescue:singleLost;}
static int lostSlot(void){return (lostPads()&1)?0:1;}
static int isPad(int i,SDL_JoystickID device){
 return g_pad[i]&&SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(g_pad[i]))==device;
}
static void padKey(char key[640],SDL_GameController *p){
 const char *serialNo=SDL_GameControllerGetSerial(p),*path=SDL_GameControllerPath(p);
 snprintf(key,640,"%04x:%04x:%s",SDL_GameControllerGetVendor(p),
  SDL_GameControllerGetProduct(p),serialNo&&*serialNo?serialNo:path?path:"");
}
static void pad_event(const SDL_Event *e){
 if(e->type==SDL_CONTROLLERDEVICEADDED){
  int ix=e->cdevice.which;
  if((virtual_pad[0]||virtual_pad[1])&&!SDL_JoystickIsVirtual(ix))return;
#ifdef __ANDROID__
  /* the cabinet's own controls are player 1, and the buttons its system
     also shows as a device (umidokey2) are not to be touched */
  {extern int port_cabinet;const char *n=SDL_JoystickNameForIndex(ix);
   if((port_cabinet&&!SDL_JoystickIsVirtual(ix))||(n&&!strncmp(n,"umidokey",8)))return;}
#endif
  SDL_JoystickID id=SDL_JoystickGetDeviceInstanceID(ix);
  if(id<0||isPad(0,id)||isPad(1,id))return;
  SDL_GameController *p=SDL_GameControllerOpen(ix);if(!p)return;
  int i=-1;char key[640];padKey(key,p);
  for(int s=0;s<(split_keyboard?1:2);s++){
   if(g_pad[s])continue;
   if(i<0)i=s;
   if(!strcmp(reservation[s],key)){i=s;break;}
  }
  if(i<0){SDL_GameControllerClose(p);return;}
  g_pad[i]=p;strcpy(reservation[i],key);
  if(pair&&i==split_id-1)InterlockedOr(&pair->connected,1<<i);
  fprintf(stderr,"[pad] player %d id %d: %s\n",i+1,id,SDL_GameControllerName(p));
 }else if(e->type==SDL_CONTROLLERDEVICEREMOVED){
  for(int i=0;i<2;i++)if(isPad(i,e->cdevice.which)){
   int active=i==pad_slot(driver_id());
   if(i==rumbling||i==triggerSlot)stop_motors();
   SDL_GameControllerClose(g_pad[i]);g_pad[i]=NULL;
   if(pair&&i==split_id-1)InterlockedAnd(&pair->connected,~(1<<i));
   if(active&&(inRace()||course_loading())){
    if(pair)InterlockedOr(&pair->rescue,1<<i);else singleLost|=1<<i;
    if(!pair||!pair->pause)g_pause_requested=1;
    fprintf(stderr,"[rescue] lost P%d motors %d/%d\n",i+1,rumbling,triggerSlot);
   }
  }
 }
}
static void peerDevices(void){
 qaDevices();
 SDL_Event e;
 while(SDL_PeepEvents(&e,1,SDL_GETEVENT,SDL_CONTROLLERDEVICEADDED,SDL_CONTROLLERDEVICEREMOVED)>0)pad_event(&e);
}
static int confirmPad(const SDL_Event *e){
 int i=lostSlot();
 if(e->type!=SDL_CONTROLLERBUTTONDOWN||
    (e->cbutton.button!=SDL_CONTROLLER_BUTTON_A&&e->cbutton.button!=SDL_CONTROLLER_BUTTON_START))return 0;
 if(!isPad(i,e->cbutton.which)||(pair&&!(pair->connected&(1<<i)))){
  if(getenv("OR2_PROBE"))fprintf(stderr,"[rescue] refused for P%d\n",i+1);
  return 0;
 }
 if(pair)InterlockedAnd(&pair->rescue,~(1<<i));else singleLost&=~(1<<i);
 fprintf(stderr,"[rescue] confirmed P%d id %d\n",i+1,e->cbutton.which);
 return 1;
}
