/* Studio renders only the guest display pass. No control, link, input,
   sound, file loader or game clock calls run in this loop. */
static struct {
 GLuint color,depth,result,fb,program,source;
 int w,h,ready;
} studio;
static void studioRelease(void){
 glDeleteTextures(1,&studio.color);glDeleteTextures(1,&studio.depth);
 glDeleteTextures(1,&studio.result);glDeleteFramebuffers(1,&studio.fb);
 if(studio.program)glDeleteProgram(studio.program);
 memset(&studio,0,sizeof studio);
}
static int studioInit(void){
 if(studio.fb)return 1;
 int w=studio.w=or2_w,h=studio.h=or2_h;
 if(!photo_surface_create(&studio.result,&studio.fb,w,h))return 0;
 glGenTextures(1,&studio.color);glGenTextures(1,&studio.depth);
 pause_texture_setup(studio.color);
 glTexImage2D(GL_TEXTURE_2D,0,GL_RGB8,w,h,0,GL_RGB,GL_UNSIGNED_BYTE,NULL);
 pause_texture_setup(studio.depth);
 glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT24,w,h,0,GL_DEPTH_COMPONENT,GL_UNSIGNED_INT,NULL);
 const char *shader[]={
 "#version 330 compatibility\nout vec2 uv;void main(){gl_Position=gl_Vertex;uv=gl_Vertex.xy*.5+.5;}",
 "#version 330 compatibility\nin vec2 uv;out vec4 outColor;uniform sampler2D scene,zMap;uniform vec4 optics;"
 "float depthAt(vec2 t){float z=texture(zMap,t).x;return (1.-z)/optics.w+z/4000.;}"
 "void main(){vec2 px=1./vec2(textureSize(scene,0));float z=depthAt(uv);"
 "float r=min(1.,abs(z-optics.z)*6.)*optics.y/(1080.*px.y);"
 "vec3 color=texture(scene,uv).rgb;float weight=1.;"
 "if(r>.5){for(int i=1;i<=32;i++){float a=float(i)*2.399963;vec2 p=uv+vec2(cos(a),sin(a))*r*sqrt(float(i)/32.)*px;"
 "float w=1.-smoothstep(.007,.06,depthAt(p)-z);color+=texture(scene,p).rgb*w;weight+=w;}}"
 "outColor=vec4(clamp(color/weight*exp2(optics.x/2.2),0.,1.),1.);}"};
 studio.program=glCreateProgram();
 for(int i=0;i<2;i++){
   GLuint sh=glCreateShader(i?GL_FRAGMENT_SHADER:GL_VERTEX_SHADER);
   glShaderSource(sh,1,shader+i,NULL);glCompileShader(sh);
   glAttachShader(studio.program,sh);glDeleteShader(sh);
 }
 GLint ok;glLinkProgram(studio.program);glGetProgramiv(studio.program,GL_LINK_STATUS,&ok);
 if(!ok){char msg[1024]={0};glGetProgramInfoLog(studio.program,sizeof msg,NULL,msg);fprintf(stderr,"[studio] %s\n",msg);studioRelease();return 0;}
 return 1;
}
/* Grab the full resolution colour and matching nonlinear depth on the
   first sprite batch, before the stock speedometer and timer. */
static void studioGrab(void){
 GLint fb,v[4],kind;
 glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&fb);glGetIntegerv(GL_VIEWPORT,v);
 if(!fb||fb==or2_target||v[2]!=or2_w||v[3]!=or2_h)return;
 glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE,&kind);
 if(kind!=GL_TEXTURE)return;
 studio.source=fb;photoPass=2;
 GLint old,unit,tex;
 glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&old);glGetIntegerv(GL_ACTIVE_TEXTURE,&unit);
 glActiveTexture(GL_TEXTURE0);glGetIntegerv(GL_TEXTURE_BINDING_2D,&tex);
 glBindFramebuffer(GL_READ_FRAMEBUFFER,fb);glReadBuffer(GL_COLOR_ATTACHMENT0);
 glBindTexture(GL_TEXTURE_2D,studio.color);glCopyTexSubImage2D(GL_TEXTURE_2D,0,0,0,0,0,or2_w,or2_h);
 glBindTexture(GL_TEXTURE_2D,studio.depth);glCopyTexSubImage2D(GL_TEXTURE_2D,0,0,0,0,0,or2_w,or2_h);
 glBindTexture(GL_TEXTURE_2D,tex);glActiveTexture(unit);glBindFramebuffer(GL_READ_FRAMEBUFFER,old);
}
static int studioScene(const Viewfinder *p){
 if(!lensHot||!lensCPU||!inRace())return 0;
 Lens camera=liveLens;
 for(int k=0;k<3;k++)camera.pos[k]+=p->offset[k];
 camera.angle[0]+=p->pitch;camera.angle[1]+=p->yaw;
 camera.fov=fminf(2.35f,2*atanf(tanf(camera.fov*.5f)/p->zoom));
 unsigned char saved[0x150];memcpy(saved,G2H(lensPtr),sizeof saved);
 uint32_t previous=rd32(GVA(0x82944b4));
 unsigned beforeFrame=g_frame;float speed=rdss(GVA(0x827a150));
 CPU nested=*lensCPU;
 studio.source=0;photoPass=1;
 glBindFramebuffer(GL_FRAMEBUFFER,or2_target);
 glViewport(0,0,or2_w,or2_h);
 glDisable(GL_SCISSOR_TEST);glEnable(GL_DEPTH_TEST);glDepthMask(GL_TRUE);
 glDepthFunc(GL_LEQUAL);glClearDepth(1.0);glEnable(GL_CULL_FACE);
 glColorMask(1,1,1,1);glDisable(GL_BLEND);glDisable(GL_STENCIL_TEST);
 if(pauseAlpha)glEnable(GL_ALPHA_TEST);
 setLens(camera);
 guest_call(&nested,0x80b897c,NULL,0);
 photoPass=0;
 if(studio.source&&p->hud){
   glActiveTexture(GL_TEXTURE0);glBindFramebuffer(GL_READ_FRAMEBUFFER,studio.source);
   glReadBuffer(GL_COLOR_ATTACHMENT0);glBindTexture(GL_TEXTURE_2D,studio.color);
   glCopyTexSubImage2D(GL_TEXTURE_2D,0,0,0,0,0,or2_w,or2_h);
 }
 setLens(baseLens);
 memcpy(G2H(lensPtr),saved,sizeof saved);
 wr32(GVA(0x82944b4),previous);
 coast.taa=0;
 if(getenv("OR2_PROBE"))fprintf(stderr,"[studio-restore] frame %d camera %d speed %d\n",g_frame==beforeFrame,!memcmp(saved,G2H(lensPtr),sizeof saved),speed==rdss(GVA(0x827a150)));
 if(getenv("OR2_PROBE"))fprintf(stderr,"[studio] f%u source=%u camera=%x fov=%.3f x=%.2f hud=%d GL=%x\n",g_frame,studio.source,lensPtr,camera.fov,camera.pos[0],p->hud,glGetError());
 return studio.source!=0;
}
static void studioFilter(const Viewfinder *p){
 glBindFramebuffer(GL_FRAMEBUFFER,studio.fb);
 glViewport(0,0,studio.w,studio.h);glDrawBuffer(GL_COLOR_ATTACHMENT0);
 glDisable(GL_SCISSOR_TEST);glDisable(GL_DEPTH_TEST);glDisable(GL_CULL_FACE);glDisable(GL_ALPHA_TEST);
 glDisable(GL_STENCIL_TEST);glDisable(GL_BLEND);glDisable(GL_FRAMEBUFFER_SRGB);
 glDisable(GL_FRAGMENT_PROGRAM_ARB);glDisable(GL_VERTEX_PROGRAM_ARB);
 glColorMask(1,1,1,1);glUseProgram(studio.program);
 glActiveTexture(GL_TEXTURE1);glBindTexture(GL_TEXTURE_2D,studio.depth);
 glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,studio.color);
 glUniform1i(glGetUniformLocation(studio.program,"scene"),0);
 glUniform1i(glGetUniformLocation(studio.program,"zMap"),1);
 glUniform4f(glGetUniformLocation(studio.program,"optics"),p->ev,p->blur,1/p->focus,sceneNear());
 glBegin(GL_QUADS);glVertex2f(-1,-1);glVertex2f(1,-1);glVertex2f(1,1);glVertex2f(-1,1);glEnd();
 glUseProgram(0);
}
static int studioFrame(const Viewfinder *p,int update,int save){
 GLint fb,read,program,unpack,unit,mode,buf,indices;
 glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&fb);glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&read);
 glGetIntegerv(GL_CURRENT_PROGRAM,&program);glGetIntegerv(GL_ACTIVE_TEXTURE,&unit);glGetIntegerv(GL_MATRIX_MODE,&mode);
 glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING,&unpack);glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&buf);glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING,&indices);
 glPushAttrib(GL_ALL_ATTRIB_BITS);glPushClientAttrib(GL_CLIENT_ALL_ATTRIB_BITS);
 glUseProgram(0);glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
 glActiveTexture(GL_TEXTURE0);glMatrixMode(GL_TEXTURE);glPushMatrix();glLoadIdentity();
 glMatrixMode(GL_PROJECTION);glPushMatrix();glMatrixMode(GL_MODELVIEW);glPushMatrix();
 int ok=studioInit();
 if(ok&&(update||!studio.ready))studio.ready=studioScene(p);
 ok=ok&&studio.ready;
 if(ok)studioFilter(p);
 if(ok&&save)ok=photo_save(studio.fb,studio.w,studio.h);
 glActiveTexture(GL_TEXTURE0);glMatrixMode(GL_TEXTURE);glPopMatrix();glMatrixMode(GL_PROJECTION);glPopMatrix();
 glMatrixMode(GL_MODELVIEW);glPopMatrix();glMatrixMode(mode);
 glBindFramebuffer(GL_DRAW_FRAMEBUFFER,fb);glBindFramebuffer(GL_READ_FRAMEBUFFER,read);
 glPopClientAttrib();glPopAttrib();glUseProgram(program);glActiveTexture(unit);
 glBindBuffer(GL_PIXEL_UNPACK_BUFFER,unpack);glBindBuffer(GL_ARRAY_BUFFER,buf);glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,indices);
 return ok;
}
