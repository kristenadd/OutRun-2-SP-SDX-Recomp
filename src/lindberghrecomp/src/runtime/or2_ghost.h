/* A spectral roadster built from transverse sections in metres. Only the
   renderer sees it. No game object, traffic slot, sound or physics update. */
static void taCamera(void){
 if(!taHasTarget||photoPass)return;
 memcpy(taView,G2H(lensPtr+0x90),sizeof taView);
 memcpy(taProjection,G2H(GVA(0x85ad780)),sizeof taProjection);
}
static void taRing(float x,float y,float z,float r,int side){
 glBegin(GL_TRIANGLE_FAN);glVertex3f(x,y,z);
 for(int j=0;j<=24;j++){
   float t=j*.261799388f,d=r*cosf(t);
   glVertex3f(x+(side?0:d),y+r*sinf(t),z+(side?d:0));
 }
 glEnd();
}
static void taBody(float a,unsigned model){
 /* z, half width, shoulder, centre height, roof half width */
 static const float shape[][5]={
   {-2.19f,.81f,.36f,.42f,.66f},{-1.94f,.95f,.50f,.53f,.69f},
   {-1.32f,.98f,.69f,.64f,.66f},{-.82f,.95f,.68f,.70f,.75f},
   {-.04f,.93f,.69f,1.16f,.61f},{.58f,.96f,.71f,1.17f,.61f},
   {1.31f,1,.79f,.84f,.72f},{1.95f,.96f,.77f,.81f,.74f},{2.09f,.90f,.71f,.73f,.72f}
 };
 glScalef(model==7?.95f:1,1,model==5?1.06f:1);
 for(int s=-1;s<=1;s+=2){
   for(int i=0;i<8;i++){
     glBegin(GL_QUAD_STRIP);
     for(int j=i;j<=i+1;j++){
       const float *p=shape[j];
       glColor4f(.03f,.23f,.57f,a*.50f);glVertex3f(s*p[1]*.95f,.15f,p[0]);
       glColor4f(.05f,.85f,.96f,a*.67f);glVertex3f(s*p[1],p[2],p[0]);
     }
     glEnd();
     for(int k=0;k<2;k++){
     glBegin(GL_QUAD_STRIP);
     for(int j=i;j<=i+1;j++){
       const float *p=shape[j];
       glColor4f(.25f,.94f,1,a*.64f);if(!k)glVertex3f(s*p[1],p[2],p[0]);
       if(i>=3&&i<=5)glColor4f(.05f,.17f,.41f,a*.8f);
       glVertex3f(s*p[4],p[3],p[0]);if(k)glVertex3f(0,p[3]+.025f,p[0]);
     }
     glEnd();
     }
   }
   for(int k=0;k<2;k++){
     glColor4f(.48f,1,1,a);glBegin(GL_LINE_STRIP);
     for(int j=0;j<9;j++){const float *p=shape[j];glVertex3f(s*p[k?4:1],p[k?3:2],p[0]);}
     glEnd();
   }
   for(int j=-1;j<=1;j+=2){
     glColor4f(.02f,.11f,.29f,a*.66f);
     glBegin(GL_QUAD_STRIP);
     for(int k=0;k<=24;k++){
       float phi=k*.261799388f,y=.34f+.34f*sinf(phi),z=j*1.31f+.34f*cosf(phi);
       glVertex3f(s*.74f,y,z);glVertex3f(s*.99f,y,z);
     }
     glEnd();
     glColor4f(.02f,.11f,.29f,a);taRing(s*.99f,.34f,j*1.31f,.34f,1);
     glColor4f(.45f,.99f,1,a);taRing(s*1.f,.34f,j*1.31f,.22f,1);
     glColor4f(.05f,.32f,.64f,a);taRing(s*1.01f,.34f,j*1.31f,.175f,1);
   }
 }
 glBegin(GL_QUADS);
 glColor4f(.02f,.23f,.51f,a);
 glVertex3f(-.83f,.15f,2);glVertex3f(.83f,.15f,2);
 glVertex3f(.9f,.71f,2.09f);glVertex3f(-.9f,.71f,2.09f);
 glColor4f(.38f,1,1,a);
 glVertex3f(-.91f,.74f,2.10f);glVertex3f(.91f,.74f,2.10f);
 glVertex3f(.91f,.70f,2.10f);glVertex3f(-.91f,.70f,2.10f);
 glVertex3f(-.82f,.22f,2.04f);glVertex3f(.82f,.22f,2.04f);
 glVertex3f(.82f,.18f,2.04f);glVertex3f(-.82f,.18f,2.04f);
 glEnd();
 glColor4f(.02f,.08f,.23f,a*.74f);glBegin(GL_QUADS);
 glVertex3f(-.84f,.42f,2.1f);glVertex3f(.84f,.42f,2.1f);
 glVertex3f(.84f,.66f,2.1f);glVertex3f(-.84f,.66f,2.1f);
 glEnd();
 for(int s=-1;s<=1;s+=2){
   glColor4f(.66f,.98f,1,a);
   taRing(s*.57f,.24f,2.08f,.062f,0);taRing(s*.72f,.24f,2.08f,.062f,0);
   for(int k=0;k<2;k++){
     float x=s*(.73f-.22f*k);
     glColor4f(1,.08f,.32f,a);taRing(x,.55f,2.11f,.095f,0);
     glColor4f(1,.68f,.50f,a);taRing(x,.55f,2.12f,.048f,0);
   }
   if(model==0||model==8){
     glColor4f(.26f,.92f,1,a);glBegin(GL_QUADS);
     glVertex3f(.78f*s,.79f,1.85f);glVertex3f(.84f*s,.79f,1.85f);
     glVertex3f(.84f*s,1.02f,1.95f);glVertex3f(.78f*s,1.02f,1.95f);
     glVertex3f(0,.98f,1.95f);glVertex3f(.96f*s,.98f,1.95f);
     glVertex3f(.96f*s,1.03f,1.95f);glVertex3f(0,1.03f,1.95f);
     glEnd();
   }
 }
}
static int taWanted(void){return taActive&&taHasTarget&&!taApart&&!pair&&!photoPass&&current.chrono[1]&&!taInvalid;}
static int taDrawGhost(void){
 if(!taActive||!taHasTarget||taApart||pair||photoPass||!current.chrono[1]||
    taInvalid)return 0;
 const TaSample *p=taAt(&taBest,taTick);if(!p)return 0;
 float d2=0;
 for(int k=0;k<3;k++){
   float d=p->pos[k]-rdss(GVA(0x8279da0)+24+4*k);
   d2+=d*d;
 }
 if(taTrace&&(rd32(GVA(0x830b7a0))||taTick%150==0))
   fprintf(stderr,"[ghost] tick%u sample%u stage%u gap%.2f previous draws%u\n",taTick,p->tick,p->stage,sqrtf(d2),taFramesDrawn);
 if(d2<.16f||d2>640000.f)return 0;
 float alpha=fminf(1,(sqrtf(d2)-.4f)*.38f)*current.chrono[1]*.10f;
 GLint old,unit;glGetIntegerv(GL_CURRENT_PROGRAM,&old);glGetIntegerv(GL_ACTIVE_TEXTURE,&unit);
 glPushAttrib(GL_ALL_ATTRIB_BITS);glUseProgram(0);
 glDisable(GL_VERTEX_PROGRAM_ARB);glDisable(GL_FRAGMENT_PROGRAM_ARB);glDisable(GL_ALPHA_TEST);
 glDisable(GL_SCISSOR_TEST);glDisable(GL_FOG);glDisable(GL_LIGHTING);glDisable(GL_CULL_FACE);
 glDisable(GL_STENCIL_TEST);glDisable(GL_COLOR_LOGIC_OP);
 for(int i=7;i>=0;i--){glActiveTexture(GL_TEXTURE0+i);glDisable(GL_TEXTURE_2D);glDisable(GL_TEXTURE_CUBE_MAP);glDisable(GL_TEXTURE_3D);}
 glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LEQUAL);glDepthMask(GL_FALSE);
 glColorMask(1,1,1,0);glPolygonMode(GL_FRONT_AND_BACK,GL_FILL);glShadeModel(GL_SMOOTH);
 glEnable(GL_BLEND);glBlendEquation(GL_FUNC_ADD);glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
 glLineWidth(fmaxf(1,or2_h/900.f));
 glMatrixMode(GL_PROJECTION);glPushMatrix();glLoadMatrixf(taProjection);
 glMatrixMode(GL_MODELVIEW);glPushMatrix();glLoadMatrixf(taView);
 glTranslatef(p->pos[0],p->pos[1],p->pos[2]);
 const float deg=360.f/65536;
 glRotatef(p->angle[1]*deg,0,1,0);glRotatef(p->angle[0]*deg,1,0,0);glRotatef(p->angle[2]*deg,0,0,1);
 taBody(alpha,taBest.info.table[0].car);
 glPopMatrix();glMatrixMode(GL_PROJECTION);glPopMatrix();
 glPopAttrib();glActiveTexture(unit);glUseProgram(old);
 taFramesDrawn++;
 return 1;
}
