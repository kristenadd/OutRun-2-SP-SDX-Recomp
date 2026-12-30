/* SDX graphics compatibility. Called on the thread owning the GL context.
   All translation happens in memory from the player's own files. */
#include <ctype.h>
static int portVP,portFP,checkingVideo;
static PFNGLPROGRAMSTRINGARBPROC driverUpload;
typedef struct VideoSource { GLuint id; GLsizei n; char *text; struct VideoSource *next; } VideoSource;
static VideoSource *originalVp;
static VideoSource **findVp(GLuint id){
    VideoSource **p=&originalVp;
    while(*p && (*p)->id!=id)p=&(*p)->next;
    return p;
}
void or2_vertex_binding(GLint *id){
    if(portVP)glGetProgramivARB(GL_VERTEX_PROGRAM_ARB,GL_PROGRAM_BINDING_ARB,id);
    else glGetIntegerv(GL_VERTEX_PROGRAM_BINDING_NV,id);
}
static void gpuError(const char *problem){
    fprintf(stderr,"[graphics-error] %s\n",problem);
    fflush(stderr);
}
static void gpuStop(const char *problem){
    gpuError(problem);
    if(!checkingVideo&&!getenv("LINDBERGH_HIDDEN")&&!getenv("OR2_LAUNCHED"))
        MessageBoxA(NULL,problem,"SDX graphics",MB_ICONWARNING|MB_OK);
    exit(5);
}
static const char *mapRegister(char kind,const char *r,char *buf){
    if(!*r)return NULL;
    if(kind=='c' || isdigit((unsigned char)*r)){
        char *end=NULL;
        long i=strtol(r,&end,10);
        if(*end || i<0 || i>255)return NULL;
        if(kind=='c'){
            if(i<8)snprintf(buf,64,"state.matrix.%s.row[%ld]",i<4?"mvp":"modelview",i%4);
            else snprintf(buf,64,"program.env[%ld]",i);
        }else snprintf(buf,64,"vertex.attrib[%ld]",i);
        return buf;
    }
    /* The game supplies its 3D meshes through generic attribute arrays.
       NV aliases them to the legacy arrays. Other drivers can keep the
       legacy color, normal and texture coordinates completely separate. */
    if(!strncmp(r,"TEX",3)&&r[3]>='0'&&r[3]<='7'&&!r[4]){
        int i=r[3]-'0';
        if(kind=='v')snprintf(buf,64,"vertex.attrib[%d]",8+i);
        else snprintf(buf,64,"result.texcoord[%d]",i);
        return buf;
    }
    static const char *const names[][2]={
      {"vOPOS","vertex.position"},{"vNRML","vertex.attrib[2]"},{"vWGHT","vertex.attrib[1]"},
      {"vCOL0","vertex.attrib[3]"},{"vCOL1","vertex.attrib[4]"},
      {"oHPOS","result.position"},{"oFOGC","result.fogcoord"},
      {"oCOL0","result.color.front.primary"},{"oCOL1","result.color.front.secondary"},
      {"oBFC0","result.color.back.primary"},{"oBFC1","result.color.back.secondary"}
    };
    for(unsigned i=0;i<sizeof(names)/sizeof(names[0]);i++)
        if(names[i][0][0]==kind&&!strcmp(names[i][0]+1,r))return names[i][1];
    return NULL;
}
static char *vertexARB(const char *src){
    const char *p=strstr(src,"!!VP2.0");
    if(!p)return NULL;
    p+=7;
    size_t room=strlen(p)*8+256;
    char *result=malloc(room);
    if(!result)return NULL;
    strcpy(result,"!!ARBvp1.0\nTEMP R0,R1,R2,R3,R4,R5,R6,R7,R8,R9,R10,R11,R12,R13,R14,R15;\n");
    char *d=result+strlen(result);
    while(*p){
        if(*p=='#'){p+=strcspn(p,"\r\n");continue;}
        if(!strncmp(p,"BB1:",4)){p+=4;continue;}
        if(d-result+80>=room){free(result);return NULL;}
        if(*p=='v'&&isdigit((unsigned char)p[1])){
            char *end=NULL;long i=strtol(p+1,&end,10);
            if(i==0)d+=sprintf(d,"vertex.position");
            else if(i>=8&&i<16)d+=sprintf(d,"vertex.attrib[%ld]",i);
            else {free(result);return NULL;}
            p=end;
        }else if((*p=='c'||*p=='o'||*p=='v')&&p[1]=='['){
            const char *e=strchr(p+2,']');char r[16],buf[64];
            if(!e||e-p>=17){free(result);return NULL;}
            memcpy(r,p+2,e-p-2);r[e-p-2]=0;
            const char *val=mapRegister(*p,r,buf);
            if(!val){free(result);return NULL;}
            memcpy(d,val,strlen(val));d+=strlen(val);p=e+1;
        }else *d++=*p++;
    }
    *d=0;
    return result;
}
GLenum or2_program_target(GLenum target){
    return portFP&&target==GL_FRAGMENT_PROGRAM_NV?GL_FRAGMENT_PROGRAM_ARB:target;
}
static void GLAPIENTRY compatBind(GLenum target,GLuint id){
    glBindProgramARB(or2_program_target(target),id);
}
static void GLAPIENTRY compatLoad(GLenum target,GLuint id,GLsizei n,const GLubyte *bytes){
    if(!bytes||n<=0||n>1048576)gpuStop("Invalid vertex program size.");
    char *source=calloc(1,(size_t)n+1);
    if(!source)gpuStop("Out of memory while reading a vertex program.");
    memcpy(source,bytes,n);
    char *arb=vertexARB(source);
    if(!arb)gpuStop("Unsupported vertex program. Verify the game files.");
    GLint old=0;
    or2_vertex_binding(&old);
    glBindProgramARB(target,id);
    driverUpload(target,GL_PROGRAM_FORMAT_ASCII_ARB,(GLsizei)strlen(arb),arb);
    GLint pos=-1;glGetIntegerv(GL_PROGRAM_ERROR_POSITION_ARB,&pos);
    if(pos>=0){
        fprintf(stderr,"[graphics] VP %u at %d: %s near %.70s\n",id,pos,glGetString(GL_PROGRAM_ERROR_STRING_ARB),arb+(pos<(int)strlen(arb)?pos:0));
        gpuStop("Vertex program rejected. Check your graphics driver and setup log.");
    }
    glBindProgramARB(target,old);
    free(arb);
    VideoSource **slot=findVp(id);
    if(!*slot)*slot=calloc(1,sizeof(VideoSource));
    if(!*slot)gpuStop("Out of memory while caching a vertex program.");
    free((*slot)->text);
    (*slot)->text=source;(*slot)->n=n;(*slot)->id=id;
}
static void GLAPIENTRY compatDelete(GLsizei n,const GLuint *ids){
    for(int i=0;i<n;i++){
        VideoSource **slot=findVp(ids[i]),*v=*slot;
        if(v){*slot=v->next;free(v->text);free(v);}
    }
    glDeleteProgramsARB(n,ids);
}
static void GLAPIENTRY compatLength(GLuint id,GLenum key,GLint *n){
    VideoSource *v=*findVp(id);*n=v&&key==GL_PROGRAM_LENGTH_NV?v->n:0;
}
static void GLAPIENTRY compatSource(GLuint id,GLenum key,GLubyte *out){
    VideoSource *v=*findVp(id);if(v&&key==GL_PROGRAM_STRING_NV)memcpy(out,v->text,v->n);
}
static void GLAPIENTRY compatParams(GLenum target,GLuint base,GLsizei n,const GLfloat *v){
    for(int i=0;i<n;i++)glProgramEnvParameter4fvARB(target,base+i,v+i*4);
}
static void GLAPIENTRY compatGet(GLenum target,GLuint i,GLenum key,GLfloat *out){
    if(key==GL_PROGRAM_PARAMETER_NV)glGetProgramEnvParameterfvARB(target,i,out);
}
/* SDX tracks MVP and modelview with the identity transform. ARB state.matrix
   evaluates the same rows at draw time, even across push/pop operations. */
static void GLAPIENTRY compatTrack(GLenum t,GLuint i,GLenum m,GLenum x){
    if(m!=GL_NONE&&(t!=GL_VERTEX_PROGRAM_NV||x!=GL_IDENTITY_NV||
      !((i==0&&m==GL_MODELVIEW_PROJECTION_NV)||(i==4&&m==GL_MODELVIEW))))
        gpuStop("Unexpected vertex matrix tracking mode.");
}
static void GLAPIENTRY compatBegin(GLuint id){glBeginQuery(GL_SAMPLES_PASSED,id);}
static void GLAPIENTRY compatEnd(void){glEndQuery(GL_SAMPLES_PASSED);}
static void GLAPIENTRY compatUpload(GLenum t,GLenum fmt,GLsizei n,const void *bytes){
    if(!portFP||t!=GL_FRAGMENT_PROGRAM_ARB||n<=0||!bytes){driverUpload(t,fmt,n,bytes);return;}
    char *fp=calloc((size_t)n+1,1);
    if(!fp)gpuStop("Out of memory while reading a fragment program.");
    memcpy(fp,bytes,n);
    char *q=strstr(fp,"OPTION NV_fragment_program2;");
    if(q)memset(q,' ',strlen("OPTION NV_fragment_program2;"));
    for(char *p=fp;*p;p++){
        if(*p=='#'){p+=strcspn(p,"\r\n");if(!*p)break;continue;}
        if((p==fp||isspace((unsigned char)p[-1]))&&
           (!strncmp(p,"ADDR",4)||!strncmp(p,"MULR",4)||!strncmp(p,"MADR",4)||!strncmp(p,"MOVR",4))){
            if(isspace((unsigned char)p[4]))p[3]=' ';
            else if(!strncmp(p+4,"_SAT",4))memcpy(p+3,"_SAT ",5);
        }
    }
    driverUpload(t,fmt,n,fp);
    free(fp);
}
static int videoInit(void){
    if(glewInit()!=GLEW_OK){gpuError("OpenGL initialization failed. Install the GPU manufacturer's driver.");return 0;}
    for(int n=0;n<16&&glGetError()!=GL_NO_ERROR;n++){}
    fprintf(stderr,"[graphics] %s / %s / %s\n",glGetString(GL_VENDOR),glGetString(GL_RENDERER),glGetString(GL_VERSION));
#ifndef OR2_PORT
    if(!GLEW_VERSION_4_3||!glCreateTextures||!glNamedFramebufferTexture||!GLEW_ARB_fragment_program||!glProgramStringARB||!glGetProgramivARB){
        gpuError("OpenGL 4.5 compatibility and ARB fragment programs required. Install your GPU manufacturer's driver.");return 0;
    }
#endif
    GLint major=0,minor=0;
    glGetIntegerv(GL_MAJOR_VERSION,&major);glGetIntegerv(GL_MINOR_VERSION,&minor);
    if(major<4||(major==4&&minor<5)){gpuError("OpenGL 4.5 or newer is required.");return 0;}
    GLint mask=0;glGetIntegerv(GL_CONTEXT_PROFILE_MASK,&mask);
    if(!(mask&GL_CONTEXT_COMPATIBILITY_PROFILE_BIT)&&!GLEW_ARB_compatibility){
        gpuError("The driver does not provide an OpenGL compatibility profile.");return 0;
    }
    int force=getenv("OR2_PROBE")&&getenv("OR2_FORCE_ARB");
    portVP=force||!GLEW_NV_vertex_program2||!glGenProgramsNV||!glLoadProgramNV||!glBindProgramNV||
        !glDeleteProgramsNV||!glIsProgramNV||!glTrackMatrixNV||!glProgramParameter4fNV||
        !glProgramParameter4fvNV||!glProgramParameters4fvNV||!glGetProgramParameterfvNV||
        !glGetProgramivNV||!glGetProgramStringNV;
    int query=force||!glBeginOcclusionQueryNV||!glEndOcclusionQueryNV||!glGetOcclusionQueryuivNV||!glGenOcclusionQueriesNV;
    portFP=force||!GLEW_NV_fragment_program2;
    if(glProgramStringARB!=compatUpload)driverUpload=glProgramStringARB;
    if(!glGenProgramsARB||!glBindProgramARB||!glDeleteProgramsARB||!glIsProgramARB||
       !glProgramEnvParameter4fvARB||!glProgramEnvParameter4fARB||!glGetProgramEnvParameterfvARB||
       (query&&(!glBeginQuery||!glEndQuery||!glGenQueries||!glGetQueryObjectuiv))){
        gpuError("Missing OpenGL program or query functions. Update your display driver.");return 0;
    }
    if(portVP){
        if(!GLEW_ARB_vertex_program||!glGetProgramEnvParameterfvARB||!glProgramEnvParameter4fvARB){
            gpuError("This driver lacks ARB vertex programs. Update your AMD, Intel or NVIDIA driver.");return 0;
        }
        GLint env=0;glGetProgramivARB(GL_VERTEX_PROGRAM_ARB,GL_MAX_PROGRAM_ENV_PARAMETERS_ARB,&env);
        if(env<215){gpuError("The driver exposes fewer than 215 vertex parameter slots.");return 0;}
        glGenProgramsNV=glGenProgramsARB;glLoadProgramNV=compatLoad;
        glBindProgramNV=compatBind;glIsProgramNV=glIsProgramARB;glDeleteProgramsNV=compatDelete;
        glGetProgramivNV=compatLength;glGetProgramStringNV=compatSource;
        glProgramParameter4fNV=glProgramEnvParameter4fARB;glProgramParameter4fvNV=glProgramEnvParameter4fvARB;
        glProgramParameters4fvNV=compatParams;glGetProgramParameterfvNV=compatGet;glTrackMatrixNV=compatTrack;
    }
    if(portFP)glProgramStringARB=compatUpload;
    if(query){
        glGenOcclusionQueriesNV=glGenQueries;glBeginOcclusionQueryNV=compatBegin;
        glEndOcclusionQueryNV=compatEnd;glGetOcclusionQueryuivNV=glGetQueryObjectuiv;
    }
    fprintf(stderr,"[graphics] vertex=%s fragment=%s queries=%s\n",portVP?"ARB":"NV",portFP?"ARB":"NV2",query?"core":"NV");
    return 1;
}
int or2_check_gpu(void){
    checkingVideo=1;
    SDL_SetMainReady();
    if(SDL_Init(SDL_INIT_VIDEO)!=0){gpuError("Cannot initialize the Windows display.");return 5;}
    SDL_Window *w=SDL_CreateWindow("SDX graphics test",0,0,320,200,SDL_WINDOW_HIDDEN|SDL_WINDOW_OPENGL);
    SDL_GLContext ctx=w?SDL_GL_CreateContext(w):NULL;
    if(!ctx)gpuError("OpenGL context creation failed. Install your GPU driver.");
    int ok=ctx&&videoInit();
    if(ok&&portVP){
        /* Test the high registers and matrix syntax used by the game. */
        const char *test="!!VP2.0\nBB1:\nMOV o[HPOS], v[OPOS];\n"
                         "DP4 o[TEX0].x, v[OPOS], c[0];\nMOV o[COL0], c[214];\nEND\n";
        GLuint id;glGenProgramsNV(1,&id);
        compatLoad(GL_VERTEX_PROGRAM_NV,id,(GLsizei)strlen(test),(const GLubyte*)test);
        glDeleteProgramsNV(1,&id);
    }
    if(ctx)SDL_GL_DeleteContext(ctx);
    if(w)SDL_DestroyWindow(w);
    SDL_Quit();
    return ok?0:5;
}
