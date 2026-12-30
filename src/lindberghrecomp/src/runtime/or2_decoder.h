/* Local tracks only. Media Foundation and resampling live on the decoder
   thread. The callback never opens a file, allocates or waits for I/O. */
#ifndef COBJMACROS
#define COBJMACROS
#endif
#include <windows.h>
#ifndef OR2_PORT
#include <initguid.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mmdeviceapi.h>
#endif
#define RADIO_FRAMES 96000
static struct {
 SDL_Thread *thread;
 SDL_atomic_t serial,quit;
 wchar_t path[1024];
 float buffer[RADIO_FRAMES*2];
 unsigned read,size;
 uint64_t played;
 int wanted,ready,done,failed;
} deck;
#ifndef OR2_PORT
static __typeof__(&MFStartup) startMF;
static __typeof__(&MFShutdown) stopMF;
static __typeof__(&MFCreateMediaType) createType;
static __typeof__(&MFCreateSourceReaderFromURL) createReader;
#endif
static int drainRadio(SDL_AudioStream *stream,int serial,uint64_t limit){
 float block[2048];
 while(SDL_AudioStreamAvailable(stream)>0){
  if(SDL_AtomicGet(&deck.serial)!=serial)return 0;
  LOCK();int room=RADIO_FRAMES-deck.size;UNLOCK();
  if(!room){SDL_Delay(12);continue;}
  int n=SDL_AudioStreamGet(stream,block,SDL_min(room,1024)*8);
  if(n<=0)return 0;
  n/=8;
  LOCK();
  if(SDL_AtomicGet(&deck.serial)!=serial){UNLOCK();return 0;}
  uint64_t count=deck.played+deck.size;
  if(count>=limit){UNLOCK();return 1;}
  if(limit-count<(unsigned)n)n=(int)(limit-count);
  unsigned pos=(deck.read+deck.size)%RADIO_FRAMES,part=SDL_min((unsigned)n,RADIO_FRAMES-pos);
  memcpy(deck.buffer+2*pos,block,part*8);
  memcpy(deck.buffer,block+part*2,(n-part)*8);
  deck.size+=n;
  if(deck.size>=4096)deck.ready=1;
  UNLOCK();
 }
 return 1;
}
#ifdef OR2_PORT
#include "port_decoder.h"
#else
static int decodeLocal(const wchar_t *path,int serial){
 IMFSourceReader *reader=NULL;
 IMFMediaType *want=NULL,*got=NULL;
 SDL_AudioStream *stream=NULL;
 UINT32 hz=0,ch=0,bits=0;
 int ok=0;uint64_t inputFrames=0;
 const DWORD audio=MF_SOURCE_READER_FIRST_AUDIO_STREAM;
 if(FAILED(createReader(path,NULL,&reader))||FAILED(createType(&want)))goto end;
 if(FAILED(IMFMediaType_SetGUID(want,&MF_MT_MAJOR_TYPE,&MFMediaType_Audio))||
    FAILED(IMFMediaType_SetGUID(want,&MF_MT_SUBTYPE,&MFAudioFormat_PCM))||
    FAILED(IMFMediaType_SetUINT32(want,&MF_MT_AUDIO_BITS_PER_SAMPLE,16))||
    FAILED(IMFSourceReader_SetCurrentMediaType(reader,audio,NULL,want))||
    FAILED(IMFSourceReader_GetCurrentMediaType(reader,audio,&got)))goto end;
 IMFMediaType_GetUINT32(got,&MF_MT_AUDIO_SAMPLES_PER_SECOND,&hz);
 IMFMediaType_GetUINT32(got,&MF_MT_AUDIO_NUM_CHANNELS,&ch);
 IMFMediaType_GetUINT32(got,&MF_MT_AUDIO_BITS_PER_SAMPLE,&bits);
 if(hz<8000||hz>384000||ch<1||ch>8||bits!=16)goto end;
 stream=SDL_NewAudioStream(AUDIO_S16LSB,ch,hz,AUDIO_F32SYS,2,OUT_RATE);
 if(!stream)goto end;
 while(SDL_AtomicGet(&deck.serial)==serial){
  DWORD flags=0;IMFSample *sample=NULL;
  HRESULT hr=IMFSourceReader_ReadSample(reader,audio,0,NULL,&flags,NULL,&sample);
  if(FAILED(hr)||(flags&(MF_SOURCE_READERF_ERROR|MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED))){
   if(sample)IMFSample_Release(sample);break;
  }
  if(sample){
   IMFMediaBuffer *buf=NULL;
   hr=IMFSample_ConvertToContiguousBuffer(sample,&buf);
   IMFSample_Release(sample);
   if(FAILED(hr))break;
   BYTE *src=NULL;DWORD len=0;
   hr=IMFMediaBuffer_Lock(buf,&src,NULL,&len);
   if(SUCCEEDED(hr)){
    if(len>16777216||len%(ch*2)||SDL_AudioStreamPut(stream,src,len)!=0)hr=E_FAIL;
    else inputFrames+=len/(ch*2);
    IMFMediaBuffer_Unlock(buf);
   }
   IMFMediaBuffer_Release(buf);
   if(FAILED(hr)||!drainRadio(stream,serial,UINT64_MAX))break;
  }
  if(flags&MF_SOURCE_READERF_ENDOFSTREAM){
   /* SDL's resampler holds back source samples for its filter.
      Feed a tail, then keep exactly the source duration. */
   uint64_t limit=(inputFrames*OUT_RATE+hz/2)/hz;
   if(hz!=OUT_RATE){
    static const int16_t tail[8*8192]={0};
    if(SDL_AudioStreamPut(stream,tail,8192*ch*2)!=0)break;
   }
   ok=!SDL_AudioStreamFlush(stream)&&drainRadio(stream,serial,limit);break;
  }
 }
end:
 if(stream)SDL_FreeAudioStream(stream);
 if(got)IMFMediaType_Release(got);
 if(want)IMFMediaType_Release(want);
 if(reader)IMFSourceReader_Release(reader);
 return ok;
}
#endif
static int radioWorker(void *unused){
 (void)unused;
#ifdef OR2_PORT
 int active=1,last=0;
#else
 HRESULT co=CoInitializeEx(NULL,COINIT_MULTITHREADED);
 HMODULE plat=LoadLibraryExW(L"mfplat.dll",NULL,LOAD_LIBRARY_SEARCH_SYSTEM32);
 HMODULE rw=LoadLibraryExW(L"mfreadwrite.dll",NULL,LOAD_LIBRARY_SEARCH_SYSTEM32);
 if(plat&&rw){
  startMF=(void*)GetProcAddress(plat,"MFStartup");stopMF=(void*)GetProcAddress(plat,"MFShutdown");
  createType=(void*)GetProcAddress(plat,"MFCreateMediaType");
  createReader=(void*)GetProcAddress(rw,"MFCreateSourceReaderFromURL");
 }
 int active=SUCCEEDED(co)&&startMF&&stopMF&&createType&&createReader&&SUCCEEDED(startMF(MF_VERSION,MFSTARTUP_FULL));
 int last=0;
#endif
 while(!SDL_AtomicGet(&deck.quit)){
  if(last==SDL_AtomicGet(&deck.serial)){SDL_Delay(12);continue;}
  wchar_t file[1024];
  LOCK();last=SDL_AtomicGet(&deck.serial);wcscpy(file,deck.path);UNLOCK();
  if(!file[0])continue;
  int ok=active&&decodeLocal(file,last);
  LOCK();
  if(last==SDL_AtomicGet(&deck.serial)){
   deck.done=1;deck.ready=deck.size>0;deck.failed=!ok||(!deck.size&&!deck.played);
   if(getenv("OR2_PROBE"))fprintf(stderr,"[custom] decoded %d queued %u failed %d\n",ok,deck.size,deck.failed);
  }
  UNLOCK();
 }
#ifndef OR2_PORT
 if(active)stopMF();
 if(rw)FreeLibrary(rw);if(plat)FreeLibrary(plat);
 if(SUCCEEDED(co))CoUninitialize();
#endif
 return 0;
}
static void radioShutdown(void){
 SDL_AtomicSet(&deck.quit,1);SDL_AtomicAdd(&deck.serial,1);
 SDL_WaitThread(deck.thread,NULL);
}
int or2_local_start(const wchar_t *path){
 if(!g_lock)return 0;
 if(path&&!deck.thread){
  deck.thread=SDL_CreateThread(radioWorker,"Coast radio",NULL);
  if(!deck.thread)return 0;
  atexit(radioShutdown);
 }
 LOCK();
 deck.read=deck.size=deck.ready=deck.failed=deck.done=0;deck.played=0;
 deck.wanted=path!=NULL;
 wcscpy(deck.path,path?path:L"");
 SDL_AtomicAdd(&deck.serial,1);
 UNLOCK();
 return 1;
}
int or2_local_state(void){
 LOCK();int s=deck.failed?-1:deck.done&&!deck.size?2:deck.ready;UNLOCK();return s;
}
static void radioMix(float *out,int frames,float gain){
 if(!deck.ready)return;
 unsigned n=SDL_min((unsigned)frames,deck.size);
 for(unsigned i=0;i<n;i++){
  unsigned k=2*((deck.read+i)%RADIO_FRAMES);
  out[2*i]+=deck.buffer[k]*gain;out[2*i+1]+=deck.buffer[k+1]*gain;
 }
 deck.read=(deck.read+n)%RADIO_FRAMES;deck.size-=n;deck.played+=n;
}
