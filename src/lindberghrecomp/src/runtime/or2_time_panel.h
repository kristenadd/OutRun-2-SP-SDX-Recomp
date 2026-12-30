/* Time Attack is a page of Pit stop. Draft settings are applied together.
   Destructive actions use a separate two-step confirmation per category. */
static void taFormat(wchar_t *out,unsigned ms){
 if(ms)swprintf(out,24,L"%02u:%02u.%03u",ms/60000,ms/1000%60,ms%1000);
 else wcscpy(out,L"\u2014");
}
static void taStageName(wchar_t *out,int stage){
 int n=1;
 while(n*(n+1)/2<=stage)n++;
 swprintf(out,8,L"%d%lc",n,L'A'+stage-n*(n-1)/2);
}
static unsigned taLeg(const TaTime *t,int stage,int count){
 if(!stage)return t->ms;
 unsigned start=stage==1?0:t->gate[stage*4-5];
 unsigned end=stage==count?t->ms:t->gate[stage*4-1];
 return end>start&&(stage==1||start)?end-start:0;
}
static void taPanel(HDC dc,HFONT title,HFONT item,HFONT hint){
 COLORREF navy=RGB(13,16,45),ice=RGB(128,235,248),gold=RGB(255,209,71),white=RGB(252,251,255),pink=RGB(255,78,123);
 pause_fill(dc,0,0,700,600,navy);sunset(dc);
 pause_text(dc,hint,33,12,L"S D X     /     L O C A L    R E C O R D S",ice);
 pause_text(dc,title,32,38,L"Time Attack Deluxe",RGB(220,36,101));
 pause_text(dc,title,30,35,L"Time Attack Deluxe",white);
 TaFile *f=taCount?taIndex+taPick:NULL;
 wchar_t caption[90],course[96]={0},leg[24]=L"Full run";
 if(f){
   const TaRoute *k=&f->route;
   swprintf(caption,90,L"%ls   /   Set %u   /   %ls   /   %+d s",
     k->mode==1?L"OutRun":k->mode==2?L"Heart Attack":k->mode==0?L"Time Attack":L"Arcade",
     k->version+1,taLevels[k->difficulty],k->bonus);
   if(k->count==15)wcscpy(course,L"All 15 stages");
   else for(int i=0;i<k->count;i++){
     wchar_t tag[8];taStageName(tag,k->stages[i]);
     if(i)wcscat(course,L"  /  ");
     wcscat(course,tag);
   }
   if(taStage){
     wchar_t tag[8];taStageName(tag,k->stages[taStage-1]);
     swprintf(leg,24,L"Stage %ls",tag);
   }
 }else wcscpy(caption,L"Single Player    /    Personal best & ghost");
 pause_text(dc,hint,33,99,caption,ice);
 if(!f){
   pause_text(dc,item,48,171,L"Finish a race to set your first time.",gold);
   pause_text(dc,hint,49,212,L"Your five fastest finishes stay here for each route and difficulty.",white);
   pause_text(dc,hint,49,242,L"Race your best ghost on your next run with the same settings.",ice);
 }else{
   pause_text(dc,hint,47,139,L"RANK",ice);pause_text(dc,hint,139,139,L"DRIVER",ice);
   pause_text(dc,hint,333,139,L"CAR",ice);pause_text(dc,hint,477,139,L"FINISH",ice);
   pause_text(dc,hint,570,139,taStage?leg:L"GAP",ice);
   for(int i=0;i<TA_ROWS;i++){
     int y=164+i*25;
     if(i%2==0)pause_fill(dc,37,y,624,24,RGB(26,30,64));
     const TaTime *t=f->table+i;
     COLORREF ink=i?white:gold;
     wchar_t s[24];
     swprintf(s,24,L"%02d",i+1);pause_text(dc,item,49,y,s,ink);
     if(!i)pause_text(dc,hint,83,y+2,L"PB",gold);
     if(i>=f->rows){pause_text(dc,hint,140,y+2,L"\u2014",ice);continue;}
     pause_text(dc,hint,140,y+2,t->name,ink);
     pause_text(dc,hint,333,y+2,taCars[t->car],ink);
     taFormat(s,t->ms);pause_text(dc,hint,469,y+2,s,ink);
     if(taStage)taFormat(s,taLeg(t,taStage,f->route.count));
     else if(i){unsigned d=t->ms-f->table[0].ms;swprintf(s,24,L"+%u.%03u",d/1000,d%1000);}
     else wcscpy(s,f->frames?L"Ghost":L"\u2014");
     pause_text(dc,hint,570,y+2,s,taStage||!i?ice:pink);
   }
 }
 const wchar_t *names[]={L"Route",L"Compare stage",L"Ghost visibility",L"Save best ghost",
                         L"Split times",L"Delete ghost only",L"Clear route & times",L"Apply & back"};
 for(int i=0;i<8;i++){
   int y=or_top()+i*or_step(),on=row==i,b=y+or_step()-4;
   POINT band[]={{41,y},{673,y},{660,b},{28,b}};
   polyInk(dc,band,4,on?gold:i==7?RGB(9,94,112):RGB(34,40,79));
   if(on)for(int j=0;j<3;j++){
     int x=38-8*j;POINT flash[]={{x,y},{x-5,y},{x-18,b},{x-13,b}};
     polyInk(dc,flash,4,j==0?pink:j==1?RGB(255,153,43):ice);
   }
   wchar_t v[96]={0};
   if(!i&&f)swprintf(v,96,L"%d/%d     %ls",taPick+1,taCount,course);
   if(i==1&&f)wcscpy(v,leg);
   if(i==2){if(draft.chrono[1])swprintf(v,96,L"%d %%",10*draft.chrono[1]);else wcscpy(v,L"Off");}
   if(i==3||i==4)wcscpy(v,draft.chrono[i==3?0:2]?L"On":L"Off");
#ifdef OR2_PORT
   const int none=i==4;               /* no split times (draw_track_card) */
#else
   const int none=0;
#endif
   int disabled=none||(!f&&(i<2||i==5||i==6))||(i==5&&f&&!f->frames);
   if(disabled)wcscpy(v,L"\u2014");
   else if(i>=5&&i<=6)wcscpy(v,taDelete==i?L"Press again to erase":L"Delete");
   COLORREF ink=on?navy:disabled?RGB(143,148,177):white;
   pause_text(dc,item,51,y+1,names[i],ink);
   if(v[0]){
     SIZE extent;SelectObject(dc,hint);GetTextExtentPoint32W(dc,v,wcslen(v),&extent);
     pause_text(dc,hint,608-extent.cx,y+3,v,on?navy:i>=5?pink:ice);
     if(!disabled&&i<5){pause_text(dc,item,325,y,L"<",ink);pause_text(dc,item,630,y,L">",ink);}
   }
 }
 const wchar_t *msg=L"Left / right   Adjust      Apply   Set route target      Esc / B   Back";
 if(taDelete)msg=L"Confirm with Enter / A. Move away or press Esc / B to cancel.";
 else if(taError||saveError)msg=taError==2?L"Unreadable record skipped. Your file was kept.":L"Save failed. Check folder permissions.";
 else if(taActive&&f&&!taSameClass(&taLive.info.route,&f->route))msg=L"Different settings. This target will apply on the next matching race.";
 pause_text(dc,hint,34,558,msg,taError||saveError||taDelete?pink:ice);
}
static void taErase(int all){
 if(!taCount)return;
 TaFile f=taIndex[taPick];wchar_t path[MAX_PATH];
 int ok=0;
 if(all)ok=taPath(path,&f.route)&&DeleteFileW(path);
 else{f.frames=0;ok=taWrite(&f,NULL);}
 if(ok){
   if(taHasTarget&&taSame(&taBest.info.route,&f.route)){
     if(all){taRelease(&taBest);taHasTarget=taNotice=0;}
     else{free(taBest.sample);taBest.sample=NULL;taBest.info.frames=0;}
   }
   if(all&&taSame(&taPreferred,&f.route))taSelected=0;
   taScan();taStage=0;
 }else taError=1;
}
static void taControl(int move,int back,int select,int delta){
 if(move||row!=taDelete)taDelete=0;
 if(back){
   if(taDelete){taDelete=0;return;}
   draft=current;page=HOME;row=quitRow;return;
 }
 if(!select&&!delta)return;
#ifdef OR2_PORT
 if(row==4)return;
#endif
 int dir=delta?delta:1;
 if(row==0&&taCount){taPick=(taPick+taCount+dir)%taCount;taStage=0;}
 else if(row==1&&taCount){int n=taIndex[taPick].route.count+1;taStage=(taStage+n+dir)%n;}
 else if(row==2)draft.chrono[1]=(draft.chrono[1]+11+dir)%11;
 else if(row==3)draft.chrono[0]^=1;
 else if(row==4)draft.chrono[2]^=1;
 else if((row==5||row==6)&&select&&taCount&&(row==6||taIndex[taPick].frames)){
   if(taDelete==row){taDelete=0;taErase(row==6);}
   else taDelete=row;
 }else if(row==7&&select){
   if(!commit_settings()){saveError=1;return;}
   if(taCount){
     taPreferred=taIndex[taPick].route;taSelected=1;
     if(taActive&&taSameClass(&taLive.info.route,&taPreferred))taTarget();
   }
   if(!current.chrono[0])taRecord=0;
   page=HOME;row=quitRow;
 }
}
