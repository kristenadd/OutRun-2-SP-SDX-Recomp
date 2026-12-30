/* Player car shadow volume. Filter only coverage: never sample scene RGB.
   The original stencil compare is 0 < stencil, with all operations KEEP. */
/* Read the existing stencil, generating the same R8 coverage and a
   16-pixel occupancy grid. No depth data leaves the GPU. */
static struct {
 GLuint cover,dilate,nearest,grid,mask;
 GLenum oldRate[2];int ready;
} softTiles;
static GLuint tileShader(const char *src){
 GLuint shader=glCreateShader(GL_COMPUTE_SHADER);
 glShaderSource(shader,1,&src,NULL);glCompileShader(shader);
 GLint ok=0;glGetShaderiv(shader,GL_COMPILE_STATUS,&ok);
 if(!ok){char msg[1024];glGetShaderInfoLog(shader,sizeof msg,NULL,msg);fprintf(stderr,"[tiles] error %s\n",msg);glDeleteShader(shader);return 0;}
 GLuint p=glCreateProgram();glAttachShader(p,shader);glDeleteShader(shader);
 glLinkProgram(p);glGetProgramiv(p,GL_LINK_STATUS,&ok);
 if(!ok){glDeleteProgram(p);return 0;}
 return p;
}

static int initSoftTiles(void){
 if(softTiles.ready)return softTiles.ready>0;
 softTiles.ready=-1;
 if(!GLEW_NV_shading_rate_image||!GLEW_VERSION_4_5)return 0;
 GLint w,h;glGetIntegerv(GL_SHADING_RATE_IMAGE_TEXEL_WIDTH_NV,&w);glGetIntegerv(GL_SHADING_RATE_IMAGE_TEXEL_HEIGHT_NV,&h);
 if(w!=16||h!=16)return 0;
 softTiles.cover=tileShader(
 "#version 450\nlayout(local_size_x=16,local_size_y=16) in;"
 "layout(binding=0) uniform usampler2D stencilTex;"
 "layout(r8,binding=0) writeonly uniform image2D coverage;"
 "layout(r8ui,binding=1) writeonly uniform uimage2D occupied;"
 "shared uint used;void main(){ivec2 i=ivec2(gl_GlobalInvocationID.xy);"
 "if(gl_LocalInvocationIndex==0u)used=0u;barrier();"
 "if(all(lessThan(i,imageSize(coverage)))){bool hit=texelFetch(stencilTex,i,0).r!=0u;"
 "if(hit)atomicOr(used,1u);imageStore(coverage,i,vec4(hit?1.:0.));}"
 "barrier();if(gl_LocalInvocationIndex==0u)imageStore(occupied,ivec2(gl_WorkGroupID.xy),uvec4(used));}");
 softTiles.dilate=tileShader(
 "#version 450\nlayout(local_size_x=16,local_size_y=16) in;"
 "layout(r8ui,binding=1) readonly uniform uimage2D occupied;"
 "layout(r8ui,binding=0) writeonly uniform uimage2D mask;"
 "layout(location=0) uniform ivec2 limit;layout(location=1) uniform int pad;"
 "void main(){ivec2 i=ivec2(gl_GlobalInvocationID.xy);if(any(greaterThan(i,limit)))return;uint used=0u;"
 "for(int y=-pad;y<=pad;y++)for(int x=-pad;x<=pad;x++)"
 "used|=imageLoad(occupied,clamp(i+ivec2(x,y),ivec2(0),limit)).x;imageStore(mask,i,uvec4(used));}");
 if(!softTiles.cover||!softTiles.dilate)return 0;
 glCreateTextures(GL_TEXTURE_2D,1,&softTiles.grid);glCreateTextures(GL_TEXTURE_2D,1,&softTiles.mask);
 glTextureStorage2D(softTiles.grid,1,GL_R8UI,256,256);glTextureStorage2D(softTiles.mask,1,GL_R8UI,256,256);
 glGenSamplers(1,&softTiles.nearest);
 glSamplerParameteri(softTiles.nearest,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
 glSamplerParameteri(softTiles.nearest,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
 softTiles.ready=1;return 1;
}
static int softCover(GLuint stencil,GLuint dst,int w,int h,float pitch){
 if(!compact4K()||!initSoftTiles()||w>4096||h>4096)return 0;
 GLint fn,ref,mask,format,sampler,mode;
 glGetIntegerv(GL_STENCIL_FUNC,&fn);glGetIntegerv(GL_STENCIL_REF,&ref);glGetIntegerv(GL_STENCIL_VALUE_MASK,&mask);
 glGetTextureLevelParameteriv(stencil,0,GL_TEXTURE_STENCIL_SIZE,&format);
 if(fn!=GL_LESS||ref||(mask&255)!=255||format!=8)return 0;
 GLint sizeX,sizeY,level,kind,bound0,bound1,rate;
 glGetTextureParameteriv(stencil,GL_TEXTURE_TARGET,&kind);
 glGetTextureParameteriv(stencil,GL_TEXTURE_BASE_LEVEL,&level);
 glGetTextureLevelParameteriv(stencil,0,GL_TEXTURE_WIDTH,&sizeX);
 glGetTextureLevelParameteriv(stencil,0,GL_TEXTURE_HEIGHT,&sizeY);
 if(kind!=GL_TEXTURE_2D||level||sizeX!=w||sizeY!=h)return 0;
 glGetIntegeri_v(GL_IMAGE_BINDING_NAME,0,&bound0);glGetIntegeri_v(GL_IMAGE_BINDING_NAME,1,&bound1);
 glGetIntegerv(GL_SHADING_RATE_IMAGE_BINDING_NV,&rate);
 if(rate||glIsEnabled(GL_SHADING_RATE_IMAGE_NV)||bound0||bound1)return 0;
 glGetIntegerv(GL_SAMPLER_BINDING,&sampler);
 glGetTextureParameteriv(stencil,GL_DEPTH_STENCIL_TEXTURE_MODE,&mode);
 glTextureParameteri(stencil,GL_DEPTH_STENCIL_TEXTURE_MODE,GL_STENCIL_INDEX);
 glBindSampler(0,softTiles.nearest);glBindTexture(GL_TEXTURE_2D,stencil);
 /* The horizontal pass still covers the entire half-resolution surface.
    Expand by the full filter support plus bilinear and half-pixel margins
    so the last blend skips only pixels whose coverage is exactly zero. */
 int gx=(w+15)/16,gy=(h+15)/16;
 glBindImageTexture(0,dst,0,GL_FALSE,0,GL_WRITE_ONLY,GL_R8);
 glBindImageTexture(1,softTiles.grid,0,GL_FALSE,0,GL_WRITE_ONLY,GL_R8UI);
 glUseProgram(softTiles.cover);glDispatchCompute(gx,gy,1);
 glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT|GL_TEXTURE_FETCH_BARRIER_BIT);
 glBindTexture(GL_TEXTURE_2D,0);glBindSampler(0,sampler);
 glTextureParameteri(stencil,GL_DEPTH_STENCIL_TEXTURE_MODE,mode);
 glBindImageTexture(0,softTiles.mask,0,GL_FALSE,0,GL_WRITE_ONLY,GL_R8UI);
 glBindImageTexture(1,softTiles.grid,0,GL_FALSE,0,GL_READ_ONLY,GL_R8UI);
 glUseProgram(softTiles.dilate);glUniform2i(0,gx-1,gy-1);
 glUniform1i(1,(int)ceilf((5.18f*pitch+3.f)/16.f));
 glDispatchCompute((gx+15)/16,(gy+15)/16,1);
 glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT|GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
 glShadingRateImageBarrierNV(GL_TRUE);
 glBindImageTexture(0,0,0,GL_FALSE,0,GL_READ_ONLY,GL_R8);
 glBindImageTexture(1,0,0,GL_FALSE,0,GL_READ_ONLY,GL_R8);
 return 1;
}
static GLuint softProgram(void){
 const char *src[]={
  "#version 330 compatibility\nout vec2 uv;void main(){gl_Position=gl_Vertex;uv=.5+.5*gl_Vertex.xy;}",
  "#version 330 compatibility\nin vec2 uv;out vec4 outColor;uniform sampler2D maskTex;"
  "uniform vec2 axis;uniform vec4 tint;uniform int pass;"
  "void main(){if(pass==0){outColor=vec4(1.);return;}if(pass==3){outColor=tint;return;}"
  " float a=texture(maskTex,uv).r*.19648255;"
  " for(int i=1;i<=3;i++){float d=i==1?1.4117647:i==2?3.2941176:5.1764706;"
  " float w=i==1?.29690696:i==2?.0944704:.01038136;"
  " a+=w*(texture(maskTex,uv+axis*d).r+texture(maskTex,uv-axis*d).r);}"
  " outColor=pass==1?vec4(a):vec4(tint.rgb,tint.a*a);}"};
 GLuint p=glCreateProgram();GLint ok;char log[512];
 for(int i=0;i<2;i++){
  GLuint sh=glCreateShader(i?GL_FRAGMENT_SHADER:GL_VERTEX_SHADER);
  glShaderSource(sh,1,&src[i],NULL);glCompileShader(sh);glGetShaderiv(sh,GL_COMPILE_STATUS,&ok);
  if(!ok){glGetShaderInfoLog(sh,sizeof log,NULL,log);fprintf(stderr,"[soft] shader error %s\n",log);glDeleteShader(sh);glDeleteProgram(p);return 0;}
  glAttachShader(p,sh);glDeleteShader(sh);
 }
 glLinkProgram(p);glGetProgramiv(p,GL_LINK_STATUS,&ok);
 if(!ok){glGetProgramInfoLog(p,sizeof log,NULL,log);fprintf(stderr,"[soft] link error %s\n",log);glDeleteProgram(p);return 0;}
 return p;
}
static void softQuad(GLuint p,int pass,float dx,float dy){
 glUniform1i(glGetUniformLocation(p,"pass"),pass);
 glUniform2f(glGetUniformLocation(p,"axis"),dx,dy);
 glBegin(GL_QUADS);glVertex2f(-1,-1);glVertex2f(1,-1);glVertex2f(1,1);glVertex2f(-1,1);glEnd();
}
static int softShadow(unsigned color){
 static GLuint program,fb,tex[2];static int width,height,failed;
 const int strength=current.fx[10],softness=current.fx[11];
 if(failed||(!softness&&strength==2)||!inRace()||!glIsEnabled(GL_STENCIL_TEST))return 0;
 GLint dst,vp[4],type,stencil,level,old,unit,unpack;
 glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&dst);glGetIntegerv(GL_VIEWPORT,vp);
 if(!dst||vp[0]||vp[1]||vp[2]!=or2_w||vp[3]!=or2_h)return 0;
 glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,GL_STENCIL_ATTACHMENT,GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE,&type);
 if(type!=GL_TEXTURE)return 0;
 glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,GL_STENCIL_ATTACHMENT,GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME,&stencil);
 glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,GL_STENCIL_ATTACHMENT,GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_LEVEL,&level);
 if(!stencil||level)return 0;
 if(!strength)return 1;
 if(!program){
  program=softProgram();if(!program){failed=1;return 0;}
  glGenFramebuffers(1,&fb);glGenTextures(2,tex);
 }
 glGetIntegerv(GL_CURRENT_PROGRAM,&old);glGetIntegerv(GL_ACTIVE_TEXTURE,&unit);
 glPushAttrib(GL_ALL_ATTRIB_BITS);
 glDisable(GL_ALPHA_TEST);glDisable(GL_BLEND);glDisable(GL_DEPTH_TEST);glDepthMask(GL_FALSE);
 glDisable(GL_CULL_FACE);glDisable(GL_VERTEX_PROGRAM_ARB);glDisable(GL_FRAGMENT_PROGRAM_ARB);
 glDisable(GL_SCISSOR_TEST);glDisable(GL_COLOR_LOGIC_OP);glColorMask(1,1,1,1);
 glPolygonMode(GL_FRONT_AND_BACK,GL_FILL);glActiveTexture(GL_TEXTURE0);
 int w=or2_w,h=or2_h,ok=0;
 if(width!=w||height!=h){
  glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING,&unpack);glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
  for(int i=0;i<2;i++){
   glBindTexture(GL_TEXTURE_2D,tex[i]);
   glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
   glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
   glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
   glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
   glTexImage2D(GL_TEXTURE_2D,0,GL_R8,w>>i,h>>i,0,GL_RED,GL_UNSIGNED_BYTE,NULL);
  }
  glBindBuffer(GL_PIXEL_UNPACK_BUFFER,unpack);
  width=w;height=h;
  fprintf(stderr,"[soft] coverage %dx%d\n",w,h);
 }
 glUseProgram(program);glUniform1i(glGetUniformLocation(program,"maskTex"),0);
 glBindTexture(GL_TEXTURE_2D,0);
 const float opacity[]={0,.60f,1.f,1.34f};
 float alpha=fminf(1.f,(color>>24)*opacity[strength]/255.f);
 glUniform4f(glGetUniformLocation(program,"tint"),(color&255)/255.f,((color>>8)&255)/255.f,((color>>16)&255)/255.f,alpha);
 if(getenv("OR2_PROBE")&&g_frame%300==0)fprintf(stderr,"[shade] f%u strength %d softness %d alpha %.3f\n",g_frame,strength,softness,alpha);
 if(!softness){
  glEnable(GL_BLEND);glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
  softQuad(program,3,0,0);ok=1;goto restore;
 }
 glBindFramebuffer(GL_DRAW_FRAMEBUFFER,fb);
 float pitch=(.65f+.95f*softness)*h/2160.f;
 int clipped=softCover(stencil,tex[0],w,h,pitch);
 if(clipped){glUseProgram(program);glDisable(GL_STENCIL_TEST);}
 else{
  glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,tex[0],0);
  glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_STENCIL_ATTACHMENT,GL_TEXTURE_2D,stencil,0);
  glDrawBuffer(GL_COLOR_ATTACHMENT0);
  if(glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE)goto restore;
  glStencilMask(0);glStencilOp(GL_KEEP,GL_KEEP,GL_KEEP);
  glClearColor(0,0,0,0);glClear(GL_COLOR_BUFFER_BIT);softQuad(program,0,0,0);
  glDisable(GL_STENCIL_TEST);
  glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_STENCIL_ATTACHMENT,GL_TEXTURE_2D,0,0);
 }
 glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,tex[1],0);
 if(glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE)goto restore;
 glBindTexture(GL_TEXTURE_2D,tex[0]);glViewport(0,0,w/2,h/2);

 softQuad(program,1,pitch/w,0);
 glBindFramebuffer(GL_DRAW_FRAMEBUFFER,dst);glViewport(0,0,w,h);
 glBindTexture(GL_TEXTURE_2D,tex[1]);glEnable(GL_BLEND);
 glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);

 if(clipped){
  const GLenum pal[]={GL_SHADING_RATE_NO_INVOCATIONS_NV,GL_SHADING_RATE_1_INVOCATION_PER_PIXEL_NV};
  for(int i=0;i<2;i++)glGetShadingRateImagePaletteNV(0,i,&softTiles.oldRate[i]);
  glShadingRateImagePaletteNV(0,0,2,pal);
  glBindShadingRateImageNV(softTiles.mask);glEnable(GL_SHADING_RATE_IMAGE_NV);
 }
 softQuad(program,2,0,pitch/h);
 if(clipped){
  glDisable(GL_SHADING_RATE_IMAGE_NV);glBindShadingRateImageNV(0);
  glShadingRateImagePaletteNV(0,0,2,softTiles.oldRate);
 }
 ok=1;
restore:
 if(!ok){failed=1;fprintf(stderr,"[soft] fallback to native stencil\n");glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_STENCIL_ATTACHMENT,GL_TEXTURE_2D,0,0);}
 glBindFramebuffer(GL_DRAW_FRAMEBUFFER,dst);glUseProgram(old);glPopAttrib();glActiveTexture(unit);
 return ok;
}
#ifdef OR2_PORT
/* from the game's thread, as or2_sprite */
#include "render_queue.h"
static void softJob(void *p){unsigned *v=p;v[1]=(unsigned)softShadow(v[0]);}
int or2_soft_shadow(unsigned color){
 if(!inRace()||(!current.fx[11]&&current.fx[10]==2))return 0;
 unsigned v[2]={color,0};glq_call(softJob,v);return (int)v[1];
}
#else
int or2_soft_shadow(unsigned color){return softShadow(color);}
#endif
