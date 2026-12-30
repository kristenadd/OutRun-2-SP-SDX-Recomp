/* Interpose only the display step. Input, sound, game logic, TAA history and
   the actual frame counter advance once per tick as in the original. */
/* Shared benchmark, one writer per seat. No disk access or frame readback.
   Keep the first 75 seconds of a run. Re-entering the menu excludes paused time. */
static void seatSample(Uint64 stamp){
 static LONG generation;static int running;static Uint64 elapsed;
 SeatTimings *out=&pair->timings[split_id-1];
 if(!inRace()||generation!=pair->resetStats){
  generation=pair->resetStats;running=0;seatPrevious=0;
  if(inRace())InterlockedExchange(&out->count,0);
  return;
 }
 if(!running){
  if(rdss(GVA(0x0827a150))<1)return;
  InterlockedExchange(&out->count,0);running=1;elapsed=0;
 }
 if(pair->pause||g_pause_requested){seatPrevious=0;return;}
 LONG n=out->count;
 if(n>=VS_SAMPLES||elapsed>=75000000ULL)return;
 Uint64 now=stamp?stamp:SDL_GetPerformanceCounter();
 if(seatPrevious){
  unsigned us=(unsigned)((now-seatPrevious)*1000000ULL/SDL_GetPerformanceFrequency());
  elapsed+=us;out->us[n]=us;InterlockedExchange(&out->count,n+1);
 }
 seatPrevious=now;
}
static void flowStamp(int full,Uint64 stamp){
 static FILE *stats;static int checked,detail;
 if(!checked){
  checked=1;
  detail=!!getenv("OR2_CLOCK_DETAILS");
  const char *path=getenv("OR2_MOTION_LOG");
  if(path&&getenv("OR2_QA_CFG")&&getenv("OR2_PROBE"))stats=fopen(path,"w");
 }
#ifdef OR2_PORT
 if(stats)fprintf(stats,"%u,%d,%llu,0,0,0,0,%u,%u,%d\n",g_frame-(stamp?1:full),full,(unsigned long long)SDL_GetPerformanceCounter(),rd32(GVA(0x830b748)),(unsigned)scorePeak,(int)serial);
 (void)detail;
#else
 if(stats){
  Uint64 now=stamp?stamp:SDL_GetPerformanceCounter();DXGI_FRAME_STATISTICS display={0};UINT present=0;
  if(hdr.swap){
   if(stamp&&!full)present=flip.midCount;
   else IDXGISwapChain_GetLastPresentCount(hdr.swap,&present);
   HRESULT hr=IDXGISwapChain_GetFrameStatistics(hdr.swap,&display);
   if(full&&g_frame%300==1){
    DWORD fg=0;GetWindowThreadProcessId(GetForegroundWindow(),&fg);
    fprintf(stderr,"[motion] DXGI stats %lx visible %d focus %d present %u\n",hr,!!IsWindowVisible(hdr.child),fg==GetCurrentProcessId(),present);
   }
  }
  fprintf(stats,detail?"%u,%d,%llu,%u,%u,%u,%llu,%u,%u,%ld,%llu,%llu,%llu\n":"%u,%d,%llu,%u,%u,%u,%llu,%u,%u,%ld\n",g_frame-(stamp?1:full),full,(unsigned long long)now,
     present,display.PresentCount,display.PresentRefreshCount,(unsigned long long)display.SyncQPCTime.QuadPart,
     stamp?flip.timer:rd32(GVA(0x830b748)),stamp?flip.score:scorePeak,stamp?flip.packet:serial,(unsigned long long)frameClock.ready,
     (unsigned long long)(stamp&&!full?flip.midDue:frameClock.due),(unsigned long long)(stamp&&!full?flip.midSubmit:frameClock.submit));
 }
#endif
}
static void finishFull(void){
 if(!flip.pending)return;
#ifndef OR2_PORT
 /* Present can synchronously message the window owner. */
 while(MsgWaitForMultipleObjects(1,&flip.done,FALSE,INFINITE,QS_SENDMESSAGE)==WAIT_OBJECT_0+1){
  MSG msg;PeekMessageW(&msg,NULL,0,0,PM_NOREMOVE);
 }
 flip.pending=0;
 if(FAILED(flip.result)){hdrFree();flowReset();return;}
 if(flip.paired){
  flowStamp(0,flip.midStamp);if(pair)seatSample(flip.midStamp);
 }
 flowStamp(1,flip.stamp);if(pair)seatSample(flip.stamp);
#endif
}
static int outputReadback(void){
 if(!getenv("LINDBERGH_SHOT"))return 0;
 if(env_int("LINDBERGH_SHOT_EVERY",0)>0)return 1;
 unsigned at=(unsigned)env_int("LINDBERGH_SHOT_FRAME",600);
 return g_frame==at||g_frame+50000==at;
}
static void drawOutput(GLuint mid){
 directSource=0;
 if(split_id&&flowDouble&&hdr.state==PRESENT_SPLIT_SDR&&hdr.w==or2_w&&hdr.h==or2_h&&
    trackNotice<0&&cardShown<0&&!g_pause_requested&&!outputReadback()&&!getenv("OR2_LEGACY_BLIT")){
  directSource=mid?mid:or2_resolved;
 }
 if(!directSource)or2_fxaa(mid,0);
}
static void flowInterpose(void){
 directSource=0;
 deferredMid=0;flowDouble=0;
 if(!current.refresh){if(pair)InterlockedExchange(&pair->readyAt[split_id-1],0);flowReset();return;}
 if(pair&&(!inRace()||flow.hz<119||flow.ready<0))InterlockedExchange(&pair->readyAt[split_id-1],0);
 if(course_loading()){flowWarm=0;flowInit();}
 if(!inRace()||g_pause_requested||retry_loading()||flow.captured!=g_frame){flowReset();return;}
 if(flowWarm<30){++flowWarm;return;}
 if(flow.prior+1!=g_frame)return;
 flowNoOutput=hdr.state<=0;
 if(pair){
  /* Each side can have a different local frame index. Use the same
     link packet for the first half-step, never an extra game tick. */
  int i=split_id-1;
  if(flowNoOutput){InterlockedExchange(&pair->readyAt[i],0);return;}
  if(!pair->readyAt[i])InterlockedExchange(&pair->readyAt[i],serial+2);
  LONG a=pair->readyAt[0],b=pair->readyAt[1];
  if(!a||!b||serial<a||serial<b)return;
 }
 if(flowNoOutput||!flowMake()){
  if(pair)InterlockedExchange(&pair->readyAt[split_id-1],0);
  return;
 }
 flowDouble=1;
 drawOutput(flow.mid);draw_track_card();
 /* Only defer the direct, overlay-free path. The current game image
    and its midpoint stay valid until the end of this same guest tick. */
 if(directSource==flow.mid&&hdr.backDirect&&hdr.spareObj&&
    (GetWindowLongW(hdr.child,GWL_STYLE)&WS_VISIBLE)&&ensureWorker()){
  deferredMid=flow.mid;return;
 }
 int limit=1,w,h;SDL_GL_GetDrawableSize(g_win.win,&w,&h);
 if(getenv("OR2_PROBE")&&g_frame==(unsigned)env_int("OR2_MID_SHOT",0))maybe_screenshot(g_frame+50000);
 GLint fb;glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&fb);glBindFramebuffer(GL_FRAMEBUFFER,0);
 if(!hdrPresent(w,h,&limit)){
  if(directSource)or2_fxaa(directSource,0);
  if(limit){glFlush();pace();}
  SDL_GL_SwapWindow(g_win.win);
 }
 flowStamp(0,0);if(pair)seatSample(0);
 glBindFramebuffer(GL_FRAMEBUFFER,fb);
 if(getenv("OR2_PROBE")&&g_frame%300==0)fprintf(stderr,"[motion] tick %u GL %x\n",g_frame,glGetError());
}
