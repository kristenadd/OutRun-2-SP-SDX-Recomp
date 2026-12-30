/* Render the same coastal artwork as Pit stop, once per new track. */
static int make_track_card(int id,int splitCard){
 enum {scale=2,W=700*scale,H=134*scale};
 BITMAPINFO bi={0};bi.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
 bi.bmiHeader.biWidth=W;bi.bmiHeader.biHeight=-H;
 bi.bmiHeader.biPlanes=1;bi.bmiHeader.biBitCount=32;
 void *pixels=NULL;HDC dc=CreateCompatibleDC(NULL);
 if(!dc)return 0;
 HBITMAP image=CreateDIBSection(dc,&bi,DIB_RGB_COLORS,&pixels,NULL,0);
 HGDIOBJ original=SelectObject(dc,image),oldFont=GetCurrentObject(dc,OBJ_FONT);
 SetMapMode(dc,MM_ANISOTROPIC);SetWindowExtEx(dc,1,1,NULL);SetViewportExtEx(dc,scale,scale,NULL);
 SetBkMode(dc,TRANSPARENT);
 HFONT label=CreateFontW(-22,0,0,0,FW_BOLD,0,0,0,DEFAULT_CHARSET,0,0,ANTIALIASED_QUALITY,0,L"Segoe UI");
 wchar_t name[80],line[80];wcscpy(name,splitCard?L"Split":id==RADIO_RETRY?L"Restarting race":trackTitle(id));
 wchar_t *suffix=wcsstr(name,L"  /  ");if(suffix)*suffix=0;
 swprintf(line,80,L"COAST RADIO    /    %02d%ls",id+1,suffix?L"    /    ORIGINAL":L"");
 if(id>=15)swprintf(line,80,L"CUSTOM RADIO    /    %02d",id-14);
 if(id==RADIO_RETRY)wcscpy(line,split_id?L"VERSUS    /    BOTH CARS":L"SINGLE PLAYER");
 HFONT title=NULL;SIZE size={0};
 for(int px=49;px>=27;px-=2){
   title=CreateFontW(-px,0,0,0,FW_HEAVY,TRUE,0,0,DEFAULT_CHARSET,0,0,ANTIALIASED_QUALITY,0,L"Segoe UI");
   if(!title)break;
   SelectObject(dc,title);GetTextExtentPoint32W(dc,name,wcslen(name),&size);
   if(px==27&&size.cx>377&&id>=15){
    int n=(int)wcslen(name);
    while(n>1&&size.cx>377){
     --n;if(n&&IS_HIGH_SURROGATE(name[n-1]))--n;
     wcscpy(name+n,L"...");GetTextExtentPoint32W(dc,name,wcslen(name),&size);
    }
   }
   if(size.cx<=377||px==27)break;
   SelectObject(dc,oldFont);DeleteObject(title);title=NULL;
 }
 int ok=original&&image&&pixels&&label&&title;
 if(ok){
   sunset(dc);
   if(splitCard){
     COLORREF accent=!taComparable?RGB(128,235,248):taDifference<0?RGB(73,255,170):taDifference>0?RGB(255,97,128):RGB(255,210,84);
     wchar_t elapsed[24],caption[72],delta[32];
     taFormat(elapsed,taMsNow);
     if(taFinishPlace){
       if(taFinishPlace>0)swprintf(caption,72,L"%ls   /   %ls",taFinishPlace==1?L"PERSONAL BEST":L"FINISH",elapsed);
       else swprintf(caption,72,L"%ls   /   %ls",taFinishPlace==-2?L"SAVE FAILED":L"FINISH",elapsed);
     }else swprintf(caption,72,L"STAGE %02d   /   S%d     %ls",taGate/4+1,taGate%4+1,elapsed);
     if(taComparable)swprintf(delta,32,L"%lc%d.%03d s",taDifference<0?L'\u2212':L'+',abs(taDifference)/1000,abs(taDifference)%1000);
     else wcscpy(delta,L"\u2014");
     pause_fill(dc,0,131,700,3,accent);
     pause_text(dc,label,27,17,caption,RGB(242,245,255));
     pause_text(dc,title,26,48,delta,accent);
   }else{
   for(int i=0;i<5;i++){
     int levels[]={10,20,14,24,12};
     pause_fill(dc,27+i*7,44-levels[i],4,levels[i],RGB(255,209,71));
   }
   pause_text(dc,label,75,17,line,RGB(128,235,248));
   int y=83-size.cy/2;
   pause_text(dc,title,27,y+3,name,RGB(218,40,103));
   pause_text(dc,title,25,y,name,RGB(255,252,239));
   }
   GdiFlush();
   glTexImage2D(GL_TEXTURE_2D,0,GL_RGB8,W,H,0,GL_BGRA,GL_UNSIGNED_BYTE,pixels);
 }
 SelectObject(dc,oldFont);if(original)SelectObject(dc,original);
 DeleteObject(title);DeleteObject(label);DeleteObject(image);DeleteDC(dc);
 return ok;
}
static int cardShown=-1;
static void draw_card(int splitCard){
 static GLuint textures[2];
 GLuint tex=textures[splitCard];
 static Uint32 start;
 int loading=retry_loading();
 float alpha;
 if(splitCard){
   if(loading||!current.chrono[2]||g_frame>=taNotice)return;
   unsigned left=taNotice-g_frame;
   alpha=fminf(1,left/20.f)*fminf(1,((taFinishPlace?301:196)-left)/9.f);
 }else{
 if(loading){cardShown=RADIO_RETRY;trackNotice=-1;}
 else {
 if(trackNotice<0&&cardShown<0)return;
 if(!inRace()){cardShown=trackNotice=-1;return;}
 int live=radioLive();
 Uint32 now=SDL_GetTicks();
 if(trackNotice>=0&&or2_request<0){
   if(live==trackNotice){if(getenv("OR2_PROBE"))fprintf(stderr,"[card] track %d\n",live);cardShown=live;start=now;}
   trackNotice=-1;
 }
 Uint32 elapsed=now-start;
 if(cardShown<0||live!=cardShown||elapsed>=3500){cardShown=-1;return;}
 }
 Uint32 elapsed=loading?500:SDL_GetTicks()-start;
 float t=fminf(1,elapsed/200.f),fade=fminf(1,(3500-elapsed)/400.f);
 alpha=(1-(1-t)*(1-t)*(1-t))*fade;
 }
 int w,h;SDL_GL_GetDrawableSize(g_win.win,&w,&h);if(w<1||h<1)return;
 int vw=w,vh=h;if(w*or2_h>h*or2_w)vw=h*or2_w/or2_h;else vh=w*or2_h/or2_w;
 GLint fb,program,unpack;
 glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&fb);glGetIntegerv(GL_CURRENT_PROGRAM,&program);
 glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING,&unpack);
 glBindFramebuffer(GL_DRAW_FRAMEBUFFER,0);glPushAttrib(GL_ALL_ATTRIB_BITS);
 glDrawBuffer(GL_BACK);glViewport(0,0,w,h);glUseProgram(0);
 glDisable(GL_SCISSOR_TEST);glDisable(GL_DEPTH_TEST);glDisable(GL_STENCIL_TEST);glDisable(GL_CULL_FACE);
 glDisable(GL_ALPHA_TEST);glDisable(GL_LIGHTING);glDisable(GL_FOG);glDisable(GL_FRAMEBUFFER_SRGB);
 glDisable(GL_VERTEX_PROGRAM_ARB);glDisable(GL_FRAGMENT_PROGRAM_ARB);glPolygonMode(GL_FRONT_AND_BACK,GL_FILL);
 glColorMask(1,1,1,1);glEnable(GL_BLEND);glBlendEquation(GL_FUNC_ADD);glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
 for(int i=7;i>=0;i--){glActiveTexture(GL_TEXTURE0+i);glDisable(GL_TEXTURE_2D);glDisable(GL_TEXTURE_CUBE_MAP);}
 glEnable(GL_TEXTURE_2D);glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
 static unsigned cached[2]={~0u,~0u};
 unsigned key=splitCard?taStamp:(unsigned)cardShown;
 if(!tex){glGenTextures(1,&tex);pause_texture_setup(tex);textures[splitCard]=tex;}
 glBindTexture(GL_TEXTURE_2D,tex);
 if(cached[splitCard]!=key){
   glPushClientAttrib(GL_CLIENT_PIXEL_STORE_BIT);glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
   glPixelStorei(GL_UNPACK_ALIGNMENT,4);glPixelStorei(GL_UNPACK_ROW_LENGTH,0);
   glPixelStorei(GL_UNPACK_SKIP_PIXELS,0);glPixelStorei(GL_UNPACK_SKIP_ROWS,0);
   if(make_track_card(cardShown,splitCard))cached[splitCard]=key;
   glPopClientAttrib();glBindBuffer(GL_PIXEL_UNPACK_BUFFER,unpack);
 }
 if(cached[splitCard]==key){
   glMatrixMode(GL_TEXTURE);glPushMatrix();glLoadIdentity();
   glMatrixMode(GL_PROJECTION);glPushMatrix();glLoadIdentity();glOrtho(0,w,h,0,-1,1);
   glMatrixMode(GL_MODELVIEW);glPushMatrix();glLoadIdentity();
   float width=.538f*vh,height=width*134/700;
   float x=(w+vw)*.5f-width-.048f*vh+(1-alpha)*.045f*vh,y=(h+vh)*.5f-height-.052f*vh;
   if(splitCard){
     width=.426f*vh;height=width*134/700;
     x=(w+vw)*.5f-width-.048f*vh+(1-alpha)*.045f*vh;
     y=(h-vh)*.5f+.165f*vh;
   }
   if(loading){
     glClearColor(.048f,.06f,.17f,1);glClear(GL_COLOR_BUFFER_BIT);
     width=fminf(.85f*w,.96f*h);height=width*134/700;
     x=(w-width)*.5f;y=(h-height)*.5f;
   }
   glColor4f(0,0,0,.32f*alpha);pause_quad(x+.004f*vh,y+.006f*vh,width,height,0);
   glColor4f(1,1,1,alpha);pause_quad(x,y,width,height,0);
   glPopMatrix();glMatrixMode(GL_PROJECTION);glPopMatrix();glMatrixMode(GL_TEXTURE);glPopMatrix();
 }
 glPopAttrib();glUseProgram(program);glBindFramebuffer(GL_DRAW_FRAMEBUFFER,fb);
}

static void draw_track_card(void){
#ifdef OR2_PORT
 /* the arcade shows no song cards or split times: only the screen of a restart is left */
 if(!retry_loading()){cardShown=trackNotice=-1;return;}
 draw_card(0);return;
#endif
 draw_card(0);
 if(!split_id&&taNotice>g_frame)draw_card(1);
}
