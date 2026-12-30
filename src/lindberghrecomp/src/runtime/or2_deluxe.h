int or2_request=-1;
static int radioTrack;
static const wchar_t *songs[]={
 L"Magical Sound Shower",L"Passing Breeze",L"Splash Wave",L"Risky Ride",L"Shiny World",L"Night Flight",L"Life Was a Bore",
 L"Splash Wave  /  Original",L"Magical Sound Shower  /  Original",L"Passing Breeze  /  Original",L"Shake the Street",
 L"Rush a Difficulty",L"Who Are You",L"Keep Your Heart",L"Last Wave"};
static int inRace(void){return rd32(GVA(0x8303cf4))==15;}
static int playing(void){
 int base=GVA(0x8375800)+rd32(GVA(0x81df85c))*0x3da00;
 if(rd32(base+4))for(int i=0;i<15;i++)if(rd32(base)==rd32(GVA(0x81df7c0)+4*i))return i;
 return -1;
}
#include "or2_radio.h"
/* Only the main race camera uses these near/far settings. Keep the
   stock reconstruction exactly for every other projection. */
static float sceneNear(void){
 float n=rdss(GVA(0x8713af0));
 return current.detail[2]&&(n==.2f||n==.4f)&&rdss(GVA(0x8713af4))==4000.f?n:.1f;
}
#include "or2_coast.h"
static void spriteGL(int enter){
 if(enter&&photoPass!=2)coastDraw();
 if(enter&&photoPass==1)studioGrab();
 static GLint vp[4];static int changed;
 if(!split_vertical&&or2_w*9<=or2_h*16)return;
 if(enter){
   glGetIntegerv(GL_VIEWPORT,vp);changed=vp[2]==or2_w&&vp[3]==or2_h;
   if(changed&&split_vertical){int h=or2_w*9/16;glViewport(0,(or2_h-h)/2,or2_w,h);}
   else if(changed){int w=or2_h*16/9;glViewport((or2_w-w)/2,0,w,or2_h);}
 }else if(changed)glViewport(vp[0],vp[1],vp[2],vp[3]);
}
#ifdef OR2_PORT
/* The game calls this from its own thread. With the GL on another (gl_thread.c)
   it has to run there, in its place among the draws; the wait for that is only
   worth it when there is something to do. */
#include "render_queue.h"
static int taWanted(void);
static int spriteDone;
static void spriteJob(void *p){spriteGL(*(int *)p);if(coastLast==g_frame)spriteDone=1;}
void or2_sprite_frame(void){spriteDone=0;}
void or2_sprite(int enter){
 if(glq_active()){
  const int wide=split_vertical||or2_w*9>or2_h*16;
  if(!wide&&!(enter&&(photoPass||(!spriteDone&&inRace()&&(coastWanted()||current.refresh||taWanted())))))return;
 }
 glq_call(spriteJob,&enter);
}
#else
void or2_sprite(int enter){spriteGL(enter);}
#endif
GLuint or2_target;
static GLuint or2_resolved;
static void pause_texture_setup(GLuint texture);
static void checkOutput(void){
 if(or2_target||!g_win.win)return;
 int w,h;SDL_GL_GetDrawableSize(g_win.win,&w,&h);
 if(!w||!h)return;
 int fits=w>=or2_w&&h>=or2_h;
#ifdef OR2_PORT
 fits=w==or2_w&&h==or2_h; /* a larger window would have to be copied out to be scaled */
#endif
 if(!split_id&&!current.refresh&&fits&&!current.advanced[0]&&!current.advanced[1]&&!current.advanced[2]&&!current.advanced[3])return;
 /* Sample the final guest frame directly, including the HUD. */
 GLint old,buf,tex,unpack;
 glGetIntegerv(GL_FRAMEBUFFER_BINDING,&old);glGetIntegerv(GL_RENDERBUFFER_BINDING,&buf);
 glGetIntegerv(GL_TEXTURE_BINDING_2D,&tex);glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING,&unpack);
 GLuint rb;glGenRenderbuffers(1,&rb);glGenFramebuffers(1,&or2_target);glBindFramebuffer(GL_FRAMEBUFFER,or2_target);
 glGenTextures(1,&or2_resolved);pause_texture_setup(or2_resolved);
 glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
 glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,or2_w,or2_h,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
 glBindBuffer(GL_PIXEL_UNPACK_BUFFER,unpack);glBindTexture(GL_TEXTURE_2D,tex);
 glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,or2_resolved,0);
 glBindRenderbuffer(GL_RENDERBUFFER,rb);
 glRenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH24_STENCIL8,or2_w,or2_h);
 glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_STENCIL_ATTACHMENT,GL_RENDERBUFFER,rb);
 if(glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE){
  glDeleteFramebuffers(1,&or2_target);glDeleteRenderbuffers(1,&rb);glDeleteTextures(1,&or2_resolved);
  or2_resolved=or2_target=0;
 }
 fprintf(stderr,"[output] %dx%d into %dx%d target %u\n",or2_w,or2_h,w,h,or2_target);
 glBindRenderbuffer(GL_RENDERBUFFER,buf);glBindFramebuffer(GL_FRAMEBUFFER,old?old:or2_target);
}
