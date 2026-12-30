#include "or2_maps.h"
/* Scene processing before Jennifer's first sprite draw, never on a reflection face. */
#include "smaa/AreaTex.h"
#include "smaa/SearchTex.h"
#include "smaa/shader.h"
#include "coast_glsl.h"
enum {D_COLOR,D_Z,D_AO,D_GLOW,D_SCENE,D_EDGES,D_WEIGHT,D_AREA,D_SEARCH,D_POINT,D_LIGHT,D_PREV,D_NEXT,D_COUNT};
static struct {GLuint program[10],tex[D_COUNT],fb;int w,h,status,aa,tw,th,valid,taa;unsigned history;} coast;
static GLuint dualTemporal;
static GLuint flowDestination(void);
static GLuint motionCopy;
static GLuint coastProgram(int pass){
 static const char *body[]={
  "void main(){occlusion();}","void main(){highlights();}","void main(){composite();}",
  "void main(){vec4 o[3];SMAAEdgeDetectionVS(uv,o);outColor=vec4(SMAALumaEdgeDetectionPS(uv,o,scene),0.,1.);}",
  "void main(){vec4 o[3];vec2 p;SMAABlendingWeightCalculationVS(uv,p,o);outColor=SMAABlendingWeightCalculationPS(uv,p,o,scene,aux,lightMap,vec4(0.));}",
  "void main(){vec4 o;SMAANeighborhoodBlendingVS(uv,o);outColor=SMAANeighborhoodBlendingPS(uv,o,scene,aux);}","void main(){sourcePoint();}","void main(){scatter();}",
  "void main(){temporal();}","void main(){outColor=vec4(texture(scene,uv).rgb,texture(aux,uv).a);}"};
 /* Store both the half-float history and the resolved image in one pass.
    On the NVIDIA path RGBA16F stores truncate to ten mantissa bits.
    Match that conversion before RGBA8 output. Half subnormals round to
    zero in RGBA8. The history itself is still written as full RGBA16F. */
 const char *dual="layout(location=1) out vec4 resolved;layout(location=2) out vec4 motionScene;\n"
  "void main(){temporal();vec3 rgb=uintBitsToFloat(floatBitsToUint(outColor.rgb)&uvec3(0xffffe000u));"
  "resolved=vec4(rgb,texture(lightMap,uv).a);motionScene=resolved;}";
 int smaa=pass>=3&&pass<=5;
#ifdef OR2_PORT
 /* 11: every second pixel's distance; 13: every second one of those; 12: the occlusion pass, reading both */
 const char *half="void main(){outColor=vec4(zAt((floor(gl_FragCoord.xy)*2.+.5)*px));}";
 const char *quarter="void main(){outColor=vec4(texelFetch(depthMap,ivec2(gl_FragCoord.xy)*2,0).r);}";
#endif
 const char *version=pass==10?"#version 420 compatibility\n":"#version 330 compatibility\n";
 if(pass==2&&split_id&&current.refresh&&GLEW_VERSION_4_2&&
    ((or2_w==3840&&or2_h==1080)||(or2_w==1920&&or2_h==2160)))
  version="#version 420 compatibility\n#define OR2_GATHER_DEPTH 1\n";
#ifdef OR2_PORT
 if(pass==12)version="#version 330 compatibility\n#define OR2_HALF_DEPTH 1\n";
#endif
 const char *vs="out vec2 uv;void main(){gl_Position=gl_Vertex;uv=gl_Vertex.xy*.5+.5;}";
 const char *decl="#define SMAA_GLSL_3 1\n#define SMAA_PRESET_HIGH 1\n#define SMAA_RT_METRICS metrics\n"
  "uniform vec4 metrics;uniform sampler2D scene,aux,lightMap;in vec2 uv;out vec4 outColor;\n";
 GLuint p=glCreateProgram();GLint ok;char log[2048];
 for(int i=0;i<2;i++){
  const char *src[]={version,i?(!smaa?coastGLSL:decl):vs,i&&smaa?coastSMAA:"","\n",
#ifdef OR2_PORT
   i&&pass==11?half:i&&pass==13?quarter:i&&pass==12?body[0]:
#endif
   i?(pass==10?dual:body[pass]):""};
  GLuint sh=glCreateShader(i?GL_FRAGMENT_SHADER:GL_VERTEX_SHADER);
  glShaderSource(sh,5,src,NULL);glCompileShader(sh);glGetShaderiv(sh,GL_COMPILE_STATUS,&ok);
  if(!ok){glGetShaderInfoLog(sh,sizeof log,NULL,log);fprintf(stderr,"[coast] shader %d error %s\n",pass,log);glDeleteShader(sh);glDeleteProgram(p);return 0;}
  glAttachShader(p,sh);glDeleteShader(sh);
 }
 if(pass==10)glBindFragDataLocation(p,0,"outColor");
 glLinkProgram(p);glGetProgramiv(p,GL_LINK_STATUS,&ok);
 if(!ok){glGetProgramInfoLog(p,sizeof log,NULL,log);fprintf(stderr,"[coast] link error %s\n",log);glDeleteProgram(p);return 0;}
 glUseProgram(p);const char *samplers[]={"scene","depthMap","aux","lightMap"};
 for(int i=0;i<4;i++)glUniform1i(glGetUniformLocation(p,samplers[i]),i);
 glUniform1i(glGetUniformLocation(p,"lightDepth"),4);
 return p;
}
static void coastAlloc(int id,int w,int h,GLenum internal,GLenum fmt,const void *data){
 glBindTexture(GL_TEXTURE_2D,coast.tex[id]);
 GLint filter=id==D_Z?GL_NEAREST:GL_LINEAR;
 glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,filter);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,filter);
 glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
 glTexImage2D(GL_TEXTURE_2D,0,internal,w,h,0,fmt,id==D_Z?GL_UNSIGNED_INT:GL_UNSIGNED_BYTE,data);
}
static void coastInit(int w,int h){
 if(!coast.status){
  coast.status=-1;
  for(int i=0;i<10;i++)if(!(coast.program[i]=coastProgram(i)))return;
  if(compact4K()&&GLEW_VERSION_4_5&&GLEW_NV_shading_rate_image)dualTemporal=coastProgram(10);
  glGenFramebuffers(1,&coast.fb);glGenTextures(D_COUNT,coast.tex);
  coastAlloc(D_AREA,AREATEX_WIDTH,AREATEX_HEIGHT,GL_RG8,GL_RG,areaTexBytes);
  coastAlloc(D_SEARCH,SEARCHTEX_WIDTH,SEARCHTEX_HEIGHT,GL_R8,GL_RED,searchTexBytes);
  coast.status=1;
 }
 if(coast.w==w&&coast.h==h)return;
 coast.w=w;coast.h=h;
 coastAlloc(D_COLOR,w,h,GL_RGBA8,GL_RGBA,NULL);
 coastAlloc(D_Z,w,h,GL_DEPTH_COMPONENT24,GL_DEPTH_COMPONENT,NULL);
 coastAlloc(D_AO,w/2,h/2,GL_RGBA16F,GL_RGBA,NULL);
 coastAlloc(D_POINT,1,1,GL_RGBA16F,GL_RGBA,NULL);
 coastAlloc(D_LIGHT,w/4,h/4,GL_RGBA8,GL_RGBA,NULL);
 coastAlloc(D_GLOW,w/4,h/4,GL_RGBA8,GL_RGBA,NULL);
 coastAlloc(D_SCENE,w,h,GL_RGBA8,GL_RGBA,NULL);
 coastAlloc(D_EDGES,w,h,GL_RG8,GL_RG,NULL);
 coastAlloc(D_WEIGHT,w,h,GL_RGBA8,GL_RGBA,NULL);
 fprintf(stderr,"[coast] scene %dx%d ready, SMAA 1x high\n",w,h);
}
static void coastHistory(void){
  if(coast.tw!=or2_w||coast.th!=or2_h){
   glActiveTexture(GL_TEXTURE0);
   coastAlloc(D_PREV,or2_w,or2_h,GL_RGBA16F,GL_RGBA,NULL);
   coastAlloc(D_NEXT,or2_w,or2_h,GL_RGBA16F,GL_RGBA,NULL);
   coast.tw=or2_w;coast.th=or2_h;coast.taa=0;
  }
}

/* Compile programs and allocate the 4K targets on the course loading
   screen. Keep the lazy path for settings changed after loading. */
static int initSoftTiles(void);
static int receiversStart(GLuint depth);
static void receiversEnd(void);
static void coastPrepare(void){
 const int *opt=current.advanced;
 if(coast.status||!(opt[0]||opt[1]||opt[2]||opt[3]))return;
 GLint prog,unit,texture;
 glGetIntegerv(GL_CURRENT_PROGRAM,&prog);
 glGetIntegerv(GL_ACTIVE_TEXTURE,&unit);glActiveTexture(GL_TEXTURE0);
 glGetIntegerv(GL_TEXTURE_BINDING_2D,&texture);
 glPushClientAttrib(GL_CLIENT_PIXEL_STORE_BIT);
 glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
 glPixelStorei(GL_UNPACK_ALIGNMENT,1);glPixelStorei(GL_UNPACK_ROW_LENGTH,0);
 glPixelStorei(GL_UNPACK_SKIP_ROWS,0);glPixelStorei(GL_UNPACK_SKIP_PIXELS,0);
 coastInit(or2_w,or2_h);
 if(coast.status==1&&opt[2])coastHistory();
 if(compact4K()&&current.fx[11])initSoftTiles();
 if(opt[1]&&opt[2])receiverInit();
 glPopClientAttrib();
 glBindTexture(GL_TEXTURE_2D,texture);glActiveTexture(unit);glUseProgram(prog);
}
#ifdef OR2_PORT
/* With SMAA the composite goes to a texture of its own, and only the last pass
   writes to the game's framebuffer. Until then the passes read its colour and
   depth where they are: no 4K copies, which Apple's driver also submits one by
   one. Private samplers give them the filtering the copies have. */
extern int glq_active(void);
static GLuint sceneTex[2],sceneSampler[2];
static int sceneDirect(void){
 static const GLenum at[2]={GL_COLOR_ATTACHMENT0,GL_DEPTH_ATTACHMENT};
 GLint name[2];
 if(glq_active()||getenv("OR2_AB"))return 0;
 for(int i=0;i<2;i++){
  GLint level=0,type=0,w=0,h=0;
  glGetFramebufferAttachmentParameteriv(GL_READ_FRAMEBUFFER,at[i],GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE,&type);
  glGetFramebufferAttachmentParameteriv(GL_READ_FRAMEBUFFER,at[i],GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME,&name[i]);
  glGetFramebufferAttachmentParameteriv(GL_READ_FRAMEBUFFER,at[i],GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_LEVEL,&level);
  if(type!=GL_TEXTURE||level)return 0;
  glGetTextureLevelParameteriv(name[i],0,GL_TEXTURE_WIDTH,&w);glGetTextureLevelParameteriv(name[i],0,GL_TEXTURE_HEIGHT,&h);
  if(w!=coast.w||h!=coast.h)return 0;
 }
 if(!sceneSampler[0]){
  glGenSamplers(2,sceneSampler);
  for(int i=0;i<2;i++){
   glSamplerParameteri(sceneSampler[i],GL_TEXTURE_MIN_FILTER,i?GL_NEAREST:GL_LINEAR);
   glSamplerParameteri(sceneSampler[i],GL_TEXTURE_MAG_FILTER,i?GL_NEAREST:GL_LINEAR);
   glSamplerParameteri(sceneSampler[i],GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
   glSamplerParameteri(sceneSampler[i],GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
  }
 }
 for(int i=0;i<4;i++)glBindSampler(i,sceneSampler[i==1]);
 sceneTex[0]=name[0];sceneTex[1]=name[1];
 return 1;
}
/* The occlusion pass reads some seventy depths a pixel, scattered widely: from
   a half-size image of its own that takes half the time. */
static GLuint halfProgram[3],halfTex[2],halfFb[2];static int halfW,halfH,halfOn;
static void halfDepth(void){
 halfOn=0;
 if(!sceneTex[0]||halfW<0)return;
 if(!halfTex[0]){
  for(int i=0;i<3;i++)if(!(halfProgram[i]=coastProgram(11+i))){halfW=-1;return;}
  glGenTextures(2,halfTex);glGenFramebuffers(2,halfFb);
 }
 glActiveTexture(GL_TEXTURE0);
 if(halfW!=coast.w||halfH!=coast.h)for(int i=0;i<2;i++){
  glBindTexture(GL_TEXTURE_2D,halfTex[i]);
  glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
  glTexImage2D(GL_TEXTURE_2D,0,GL_R32F,coast.w/2>>i,coast.h/2>>i,0,GL_RED,GL_FLOAT,NULL);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER,halfFb[i]);
  glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,halfTex[i],0);
  if(glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE){halfW=-1;return;}
 }
 halfW=coast.w;halfH=coast.h;
 for(int i=0;i<2;i++){
  GLuint p=halfProgram[2*i];
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER,halfFb[i]);
  glViewport(0,0,halfW/2>>i,halfH/2>>i);glClearColor(0,0,0,0);glClear(GL_COLOR_BUFFER_BIT);
  glUseProgram(p);glActiveTexture(GL_TEXTURE1);glBindTexture(GL_TEXTURE_2D,i?halfTex[0]:sceneTex[1]);
  glUniform1f(glGetUniformLocation(p,"nearZ"),sceneNear());
  glUniform4f(glGetUniformLocation(p,"metrics"),1.f/halfW,1.f/halfH,halfW,halfH);
  glBegin(GL_QUADS);glVertex2f(-1,-1);glVertex2f(1,-1);glVertex2f(1,1);glVertex2f(-1,1);glEnd();
 }
 halfOn=1;
}
static void sceneDirectEnd(void){
 if(!sceneTex[0])return;
 for(int i=0;i<4;i++)glBindSampler(i,0);
 sceneTex[0]=sceneTex[1]=0;
}
#endif
static void coastBind(int unit,int id){
#ifdef OR2_PORT
 if(sceneTex[0]&&(id==D_COLOR||id==D_Z)){
  glActiveTexture(GL_TEXTURE0+unit);glBindTexture(GL_TEXTURE_2D,sceneTex[id==D_Z]);return;
 }
#endif
 glActiveTexture(GL_TEXTURE0+unit);glBindTexture(GL_TEXTURE_2D,coast.tex[id]);
}
/* During TAA, all depth reads are made into separate intermediate FBOs.
   Sample the original D24 plane there with a private nearest sampler.
   The final resolve writes to the game FBO, so never bind it there. */
static GLuint coastDepth,coastNearest;
static GLuint sceneDepth(void){
 if(!split_id||!GLEW_VERSION_4_5)return 0;
 GLint name=0,level=0,type=0,bits=0,w=0,h=0;
 glGetFramebufferAttachmentParameteriv(GL_READ_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME,&name);
 glGetFramebufferAttachmentParameteriv(GL_READ_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_LEVEL,&level);
 if(!name||level)return 0;
 glGetTextureParameteriv(name,GL_TEXTURE_TARGET,&type);
 if(type!=GL_TEXTURE_2D)return 0;
 glGetTextureLevelParameteriv(name,0,GL_TEXTURE_DEPTH_SIZE,&bits);
 glGetTextureLevelParameteriv(name,0,GL_TEXTURE_WIDTH,&w);
 glGetTextureLevelParameteriv(name,0,GL_TEXTURE_HEIGHT,&h);
 if(bits!=24||w!=coast.w||h!=coast.h)return 0;
 if(!coastNearest){
  glGenSamplers(1,&coastNearest);
  if(!coastNearest)return 0;
  glSamplerParameteri(coastNearest,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
  glSamplerParameteri(coastNearest,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
  glSamplerParameteri(coastNearest,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
  glSamplerParameteri(coastNearest,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
 }
 return name;
}
static int coastPass(int n,int dst,GLuint target,int src,int aux,int glow){
 int w=coast.w,h=coast.h,scale=n==0?2:(n==1||n==7)?4:1;
 glBindFramebuffer(GL_DRAW_FRAMEBUFFER,dst<0?target:coast.fb);
 if(dst>=0){
  glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,coast.tex[dst],0);
  if(n==10){
   GLenum outputs[3]={GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1,GL_COLOR_ATTACHMENT2};glDrawBuffers(motionCopy?3:2,outputs);
  }else glDrawBuffer(GL_COLOR_ATTACHMENT0);
  if(glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE){
   if(n==10){dualTemporal=0;return 0;}
   coast.status=-1;fprintf(stderr,"[coast] framebuffer error %d\n",n);return 0;
  }
 }
 glViewport(0,0,n==6?1:w/scale,n==6?1:h/scale);
#ifdef OR2_PORT
 if(dst>=0){glClearColor(0,0,0,0);glClear(GL_COLOR_BUFFER_BIT);} /* all of it is drawn over: nothing to load */
 else
#endif
 if(n==3){glClearColor(0,0,0,0);glClear(GL_COLOR_BUFFER_BIT);}
 coastBind(0,src);
 if(coastDepth&&dst>=0){
  glActiveTexture(GL_TEXTURE1);glBindTexture(GL_TEXTURE_2D,coastDepth);
 }else coastBind(1,D_Z);
 coastBind(2,aux);coastBind(3,glow);
#ifdef OR2_PORT
 if(n==0&&halfOn){
  glActiveTexture(GL_TEXTURE1);glBindTexture(GL_TEXTURE_2D,halfTex[0]);
  glActiveTexture(GL_TEXTURE2);glBindTexture(GL_TEXTURE_2D,halfTex[1]);glBindSampler(2,sceneSampler[1]);
 }
 GLuint p=n==0&&halfOn?halfProgram[1]:n==10?dualTemporal:coast.program[n];
#else
 GLuint p=n==10?dualTemporal:coast.program[n];
#endif
 glUseProgram(p);
#ifdef OR2_PORT
 if(n==0&&halfOn)glUniform1f(glGetUniformLocation(p,"farTaps"),8.f);
#endif
 glUniform1f(glGetUniformLocation(p,"nearZ"),sceneNear());
 if(n==2)glUniform1f(glGetUniformLocation(p,"cutoutAA"),current.detail[3]*(current.advanced[2]?.065f:.12f));
 glUniform4f(glGetUniformLocation(p,"metrics"),1.f/w,1.f/h,w,h);
 int *a=current.fx;
 glUniform4f(glGetUniformLocation(p,"fx"),a[0]*.68f,a[1]*.175f,a[8]*.22f,g_frame*.016667f);
 int *opt=current.advanced;
 int mapped=opt[1]&&sunMap.frame==g_frame&&sunMap.draws&&target==sunMap.target;
 glUniform4f(glGetUniformLocation(p,"light"),a[4]*.083f*or2_sun,a[6]*.09f*or2_bloom,a[7],mapped?1.f:0.f);
 if(n==2&&mapped){glActiveTexture(GL_TEXTURE4);glBindTexture(GL_TEXTURE_2D,sunMap.tex);}
 glUniform4f(glGetUniformLocation(p,"advanced"),opt[0]*.165f,mapped?1.f/sunMap.size:0,
              .21f*opt[2]+.12f,coast.valid);
 glBegin(GL_QUADS);glVertex2f(-1,-1);glVertex2f(1,-1);glVertex2f(1,1);glVertex2f(-1,1);glEnd();
#ifdef OR2_PORT
 if(n==0&&halfOn)glBindSampler(2,sceneSampler[0]);
#endif
 return 1;
}
/* Optional A/B check runs before sprites. Log counts only, never save scene data. */
static void advancedProbe(GLuint target){
 if(!getenv("OR2_PROBE")||!getenv("OR2_AB")||g_frame%300||!current.advanced[2])return;
 size_t count=(size_t)or2_w*or2_h;
 unsigned char *a=malloc(count*4),*b=malloc(count*4);
 if(!a||!b){free(a);free(b);return;}
 GLint pack;glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&pack);glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
 glPixelStorei(GL_PACK_ALIGNMENT,1);glPixelStorei(GL_PACK_ROW_LENGTH,0);
 glPixelStorei(GL_PACK_SKIP_ROWS,0);glPixelStorei(GL_PACK_SKIP_PIXELS,0);
 glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,coast.tex[D_SCENE]);
 glGetTexImage(GL_TEXTURE_2D,0,GL_RGBA,GL_UNSIGNED_BYTE,a);
 for(int i=0;i<3;i++){
  if(i<2){
   int level=current.advanced[i];current.advanced[i]=0;
   coastPass(2,D_WEIGHT,target,D_COLOR,D_AO,D_LIGHT);
   current.advanced[i]=level;
  }
  glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,coast.tex[i==2?D_NEXT:D_WEIGHT]);
  glGetTexImage(GL_TEXTURE_2D,0,GL_RGBA,GL_UNSIGNED_BYTE,b);
  int changed=0,large=0,peak=0;
  for(size_t j=0;j<count*4;j+=4){
   int d=abs(a[j]-b[j])+abs(a[j+1]-b[j+1])+abs(a[j+2]-b[j+2]);
   changed+=d>0;large+=d>9;if(d>peak)peak=d;
  }
  fprintf(stderr,"[compare] frame %u %s changed %d >9 %d peak %d\n",g_frame,i==0?"SSR":i==1?"Maps":"TAA",changed,large,peak);
 }
 glBindBuffer(GL_PIXEL_PACK_BUFFER,pack);free(a);free(b);
}
static void flowReset(void);
static void flowCapture(GLuint target);
static int taDrawGhost(void);
static unsigned coastLast=~0u; /* the frame it last ran in */
static int coastWanted(void){
 const int *a=current.fx,*opt=current.advanced;
 return a[0]|a[1]|a[3]|a[4]|a[5]|a[6]|a[7]|a[8]|opt[0]|opt[1]|opt[2]|opt[3]|current.detail[3];
}
static void coastDraw(void){
#define last coastLast
 if((last==g_frame&&!photoPass)||!inRace()||coast.status<0)return;
 GLint target,vp[4],read,old,unpack,unit,sampler=0;
 glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&target);
 extern GLuint or2_target;
 if(!target||target==or2_target)return;
 glGetIntegerv(GL_VIEWPORT,vp);
 if(vp[2]!=or2_w||vp[3]!=or2_h)return;
 GLint kind=0,face=0,color=0;
 glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE,&color);
 if(color!=GL_TEXTURE)return;
 glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE,&kind);
 glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_CUBE_MAP_FACE,&face);
 if(kind!=GL_TEXTURE||face)return;
 last=g_frame;motionCopy=0;
#undef last
 int *a=current.fx,*opt=current.advanced,taa=opt[2],aa=a[5]&&!taa;
 if(!(a[0]|a[1]|a[3]|a[4]|aa|a[6]|a[7]|a[8]|opt[0]|opt[1]|opt[3]|taa|current.detail[3])){
   taDrawGhost();if(current.refresh&&!photoPass)flowCapture(target);return;
 }
 glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&read);glGetIntegerv(GL_CURRENT_PROGRAM,&old);
 glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING,&unpack);glGetIntegerv(GL_ACTIVE_TEXTURE,&unit);
 glPushAttrib(GL_ALL_ATTRIB_BITS);glPushClientAttrib(GL_CLIENT_PIXEL_STORE_BIT);
 glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);glPixelStorei(GL_UNPACK_ALIGNMENT,1);glPixelStorei(GL_UNPACK_ROW_LENGTH,0);
 glPixelStorei(GL_UNPACK_SKIP_ROWS,0);glPixelStorei(GL_UNPACK_SKIP_PIXELS,0);
 glDisable(GL_SCISSOR_TEST);glDisable(GL_BLEND);glDisable(GL_CULL_FACE);glDisable(GL_ALPHA_TEST);
 glDisable(GL_DEPTH_TEST);glDepthMask(GL_FALSE);glDisable(GL_STENCIL_TEST);glDisable(GL_FRAMEBUFFER_SRGB);
 glDisable(GL_VERTEX_PROGRAM_ARB);glDisable(GL_FRAGMENT_PROGRAM_ARB);glDisable(GL_COLOR_LOGIC_OP);
 glColorMask(1,1,1,1);glPolygonMode(GL_FRONT_AND_BACK,GL_FILL);glActiveTexture(GL_TEXTURE0);
 glBindFramebuffer(GL_READ_FRAMEBUFFER,target);
 if(g_frame%300==0&&getenv("OR2_PROBE"))fprintf(stderr,"[frustum] %u n %f f %f detail %d\n",g_frame,rdss(GVA(0x8713af0)),rdss(GVA(0x8713af4)),rd32(GVA(0x85a6260)));
 int masked=taa&&target==sunMap.target&&receiversStart(sceneDepth());
 sunReplay();if(masked)receiversEnd();refCheck(masked);
 if(getenv("OR2_PROBE")&&g_frame%300==0)fprintf(stderr,"[receiver] %u %d GL %x\n",g_frame,masked,glGetError());
 coastInit(or2_w,or2_h);if(coast.status<0)goto restore;
 glBindFramebuffer(GL_READ_FRAMEBUFFER,target);glReadBuffer(GL_COLOR_ATTACHMENT0);
#ifdef OR2_PORT
 if(!(aa&&sceneDirect()))
#endif
 {coastBind(0,D_COLOR);glCopyTexSubImage2D(GL_TEXTURE_2D,0,0,0,0,0,or2_w,or2_h);}
 coastDepth=taa?sceneDepth():0;
 if(coastDepth){
  glGetIntegeri_v(GL_SAMPLER_BINDING,1,&sampler);
  glBindSampler(1,coastNearest);
 }else
#ifdef OR2_PORT
 if(!sceneTex[0])
#endif
 {
  coastBind(1,D_Z);glCopyTexSubImage2D(GL_TEXTURE_2D,0,0,0,0,0,or2_w,or2_h);
 }
 if((a[4]||a[6]||a[8])&&!coastPass(1,D_GLOW,target,D_COLOR,D_COLOR,D_COLOR))goto restore;
 if((a[4]||a[8])&&!coastPass(6,D_POINT,target,D_COLOR,D_COLOR,D_GLOW))goto restore;
#ifdef OR2_PORT
 if(a[0]||a[1]||a[8])halfDepth();
#endif
 if((a[0]||a[1]||a[8])&&!coastPass(0,D_AO,target,D_COLOR,D_COLOR,D_POINT))goto restore;
 if((a[4]||a[6])&&!coastPass(7,D_LIGHT,target,D_COLOR,D_POINT,D_GLOW))goto restore;
 if(!coastPass(2,(aa||taa)?D_SCENE:-1,target,D_COLOR,D_AO,D_LIGHT))goto restore;
 if(taa){
  coastHistory();
  coast.valid=coast.history+1==g_frame&&coast.taa==taa;
  int dual=0;
  if(dualTemporal){
   GLint colorTex=0,level=0,fmt=0,kind=0;
   glGetNamedFramebufferAttachmentParameteriv(target,GL_COLOR_ATTACHMENT0,GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_LEVEL,&level);
   glGetNamedFramebufferAttachmentParameteriv(target,GL_COLOR_ATTACHMENT0,GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME,&colorTex);
   glGetTextureParameteriv(colorTex,GL_TEXTURE_TARGET,&kind);
   glGetTextureLevelParameteriv(colorTex,0,GL_TEXTURE_INTERNAL_FORMAT,&fmt);
   if(!level&&kind==GL_TEXTURE_2D&&fmt==GL_RGBA8){
    glNamedFramebufferTexture(coast.fb,GL_COLOR_ATTACHMENT1,colorTex,0);
    /* Save the identical RGBA8 pre-HUD image alongside the TAA resolve.
       Only attach the history destination when interpolation can use it. */
    motionCopy=flowDestination();
    if(motionCopy)glNamedFramebufferTexture(coast.fb,GL_COLOR_ATTACHMENT2,motionCopy,0);
    dual=coastPass(10,D_NEXT,target,D_SCENE,D_PREV,D_COLOR);
    if(motionCopy)glNamedFramebufferTexture(coast.fb,GL_COLOR_ATTACHMENT2,0,0);
    if(!dual)motionCopy=0;
    glNamedFramebufferTexture(coast.fb,GL_COLOR_ATTACHMENT1,0,0);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
   }
  }
  if(!dual&&(!coastPass(8,D_NEXT,target,D_SCENE,D_PREV,D_COLOR)||
     !coastPass(9,-1,target,D_NEXT,D_COLOR,D_COLOR)))goto restore;
  advancedProbe(target);
  GLuint oldTex=coast.tex[D_PREV];coast.tex[D_PREV]=coast.tex[D_NEXT];coast.tex[D_NEXT]=oldTex;
  coast.taa=taa;coast.history=g_frame;coast.aa=1;
 }
 if(aa&&coastPass(3,D_EDGES,target,D_SCENE,D_AREA,D_SEARCH)&&
    coastPass(4,D_WEIGHT,target,D_EDGES,D_AREA,D_SEARCH)&&
#ifdef OR2_PORT
    (sceneDirectEnd(),1)&&
#endif
    coastPass(5,-1,target,D_SCENE,D_WEIGHT,D_SEARCH))coast.aa=1;
 glBindFramebuffer(GL_DRAW_FRAMEBUFFER,target);
 if(taDrawGhost())motionCopy=0; /* include it in the optical half-step */
 if(current.refresh&&!photoPass)flowCapture(target);
 if(getenv("OR2_PROBE")&&g_frame%300==0)fprintf(stderr,"[coast] f%u preset %d AA %d SSR %d map %d draws %u target %d/%d TAA %d history %d GL %x\n",g_frame,current.style,coast.aa,opt[0],sunMap.size,sunMap.draws,sunMap.target,target,taa,coast.valid,glGetError());
restore:
#ifdef OR2_PORT
 sceneDirectEnd();
#endif
 if(coastDepth){glBindSampler(1,sampler);coastDepth=0;}
 glUseProgram(old);glBindFramebuffer(GL_DRAW_FRAMEBUFFER,target);glBindFramebuffer(GL_READ_FRAMEBUFFER,read);
 glPopClientAttrib();glBindBuffer(GL_PIXEL_UNPACK_BUFFER,unpack);glPopAttrib();glActiveTexture(unit);
}

#include "or2_soft.h"
#include "or2_receivers.h"
