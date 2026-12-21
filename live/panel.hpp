#pragma once
#include <vector>
#include <chrono>

struct Choice { HWND handle; DWORD pid; };
struct Panel {
    HWND window{},list{},startButton{},status{},details{},mode{},cap{};
    using Clock=std::chrono::steady_clock;
    HANDLE timer=CreateWaitableTimerExW(nullptr,nullptr,2,TIMER_ALL_ACCESS);
    Clock::time_point next{};
    std::chrono::nanoseconds period{};
    bool waiting=false,uncapped=true;
    int selectedRate()const{
        constexpr int rates[]{0,60,48,30};
        return rates[SendMessage(cap,CB_GETCURSEL,0,0)];
    }
    Filter chosen()const{return SendMessage(mode,CB_GETCURSEL,0,0)==1?Filter::History:Filter::Fine;}
    void schedule(){
        auto now=Clock::now();
        next+=period;
        if(next<=now)next=now+period;
        LARGE_INTEGER due{};
        due.QuadPart=-std::max<long long>(1,std::chrono::duration_cast<std::chrono::nanoseconds>(next-now).count()/100);
        if(!SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE))stop(L"无法启动输出定时器");
    }
    std::vector<Choice> choices;
    std::unique_ptr<Live> live;
    Choice selected{};
    ULONGLONG last=0;
    Filter filter=Filter::Adaptive;
    bool monitoring=false;
    std::unique_ptr<Live> previous;
    ULONGLONG resumeAt=0,holdUntil=0;
    unsigned pauses=0,resizes=0,burst=0;
    ULONGLONG burstStart=0;
    bool focusReady(bool active,bool immediate,ULONGLONG now){
        if(active){lostFocus=0;return now>=resumeAt;}
        if(!lostFocus)lostFocus=now;
        if(immediate || now-lostFocus>=180)resumeAt=now+350;
        return false;
    }
    ULONGLONG lostFocus=0,unstable=0;
    RECT pending{};
    unsigned retries=0;
    ULONGLONG retryStart=0;
    void deferResize(){
        if(live && live->frames && !live->displayChanged()){
            live->retire();
            previous=std::move(live);
            holdUntil=GetTickCount64()+15000;
        }else live.reset();
        resizes++;
        ULONGLONG now=GetTickCount64();
        if(!retries || now-retryStart>5000){retries=0;retryStart=now;}
        if(++retries>4){
            stop(L"游戏窗口尺寸反复变化，已暂停放大");
            SetWindowText(details,L"请在游戏里选窗口模式并固定分辨率，再启动无边框输出。");
            return;
        }
        unstable=now;
        GetWindowRect(selected.handle,&pending);
        SetWindowText(status,L"等待窗口尺寸稳定");
    }
    int dpi=96;
    struct Slot { HWND child; int x,y,w,h; };
    std::vector<Slot> slots;
    HWND title{};
    bool moving=false,layoutBusy=false;
    ULONGLONG nextDisplayCheck=0;
    HFONT body{},heading{};
    HBRUSH background=CreateSolidBrush(RGB(16,24,36));
    ~Panel(){if(timer)CloseHandle(timer);DeleteObject(body);DeleteObject(heading);DeleteObject(background);}
    int px(int v)const{return MulDiv(v,dpi,96);}
    HWND control(const wchar_t* type,const wchar_t* text,int id,int x,int y,int w,int h,DWORD style=0){
        auto c=CreateWindowEx(0,type,text,WS_CHILD|WS_VISIBLE|style,px(x),px(y),px(w),px(h),window,
            reinterpret_cast<HMENU>(INT_PTR(id)),GetModuleHandle(nullptr),nullptr);
        slots.push_back({c,x,y,w,h});
        return c;
    }
    static BOOL CALLBACK collect(HWND h,LPARAM param){
        auto& p=*reinterpret_cast<Panel*>(param);
        DWORD pid=0;GetWindowThreadProcessId(h,&pid);
        if(!IsWindowVisible(h)||pid==GetCurrentProcessId()||h==GetShellWindow()||
           (GetWindowLongPtr(h,GWL_EXSTYLE)&WS_EX_TOOLWINDOW))return TRUE;
        wchar_t name[256]{};
        if(GetWindowText(h,name,256)>0){
            p.choices.push_back({h,pid});
            SendMessage(p.list,CB_ADDSTRING,0,LPARAM(name));
        }
        return TRUE;
    }
    void refresh(){
        choices.clear();SendMessage(list,CB_RESETCONTENT,0,0);
        EnumWindows(collect,LPARAM(this));
        SendMessage(list,CB_SETCURSEL,0,0);
        SetWindowText(status,choices.empty()?L"请先打开游戏，再点刷新":L"就绪   ·   请选择游戏");
    }
    void layout(RECT pos, int screenDpi){
        if(layoutBusy || !mode || IsIconic(window))return;
        layoutBusy=true;
        MONITORINFO info{sizeof(info)};
        GetMonitorInfo(MonitorFromRect(&pos,MONITOR_DEFAULTTONEAREST),&info);
        RECT work=info.rcWork;
        RECT border{};
        AdjustWindowRectExForDpi(&border,GetWindowLong(window,GWL_STYLE),FALSE,0,screenDpi);
        int bw=border.right-border.left,bh=border.bottom-border.top;
        dpi=std::max(1,std::min({screenDpi,int((work.right-work.left-bw)*96/556),
            int((work.bottom-work.top-bh)*96/452)}));
        int w=px(556)+bw,h=px(452)+bh;
        if(!moving){
            pos.left=std::clamp(pos.left,work.left,std::max(work.left,work.right-w));
            pos.top=std::clamp(pos.top,work.top,std::max(work.top,work.bottom-h));
        }
        SetWindowPos(window,nullptr,pos.left,pos.top,w,h,SWP_NOZORDER|SWP_NOACTIVATE);
        HFONT oldBody=body,oldHeading=heading;
        auto font=[&](int height,int weight){return CreateFont(-px(height),0,0,0,weight,0,0,0,
            DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Microsoft YaHei UI");};
        body=font(15,400);heading=font(26,700);
        for(auto c:slots){
            SendMessage(c.child,WM_SETFONT,WPARAM(c.child==title?heading:body),FALSE);
            if(c.child==list || c.child==mode || c.child==cap){
                SendMessage(c.child,CB_SETITEMHEIGHT,0,px(26));
                SendMessage(c.child,CB_SETITEMHEIGHT,WPARAM(-1),px(26));
            }
            MoveWindow(c.child,px(c.x),px(c.y),px(c.w),px(c.h),FALSE);
        }
        SendMessage(list,CB_SETDROPPEDWIDTH,px(490),0);
        DeleteObject(oldBody);DeleteObject(oldHeading);
        RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN);
        layoutBusy=false;
    }
    void fit(){
        RECT r{};GetWindowRect(window,&r);
        layout(r,GetDpiForWindow(window));
    }
    void init(HWND h){
        window=h;dpi=GetDpiForWindow(h);
        title=control(L"STATIC",L"织光   LumaWeave Live",0,28,22,385,44);

        control(L"STATIC",L"0.2   /   SDR",0,415,32,112,26,SS_RIGHT);
        control(L"STATIC",L"游戏窗口",0,28,82,160,25);
        list=control(L"COMBOBOX",L"",1,28,111,400,290,CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS|WS_VSCROLL|WS_TABSTOP);

        control(L"BUTTON",L"刷新",2,440,108,88,34,BS_OWNERDRAW|WS_TABSTOP);
        control(L"BUTTON",L"右上角性能监测  ·  关",8,288,150,240,33,BS_OWNERDRAW|WS_TABSTOP);
        control(L"STATIC",L"显示方式",0,28,161,180,24);
        DWORD combo=CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS|WS_TABSTOP;
        mode=control(L"COMBOBOX",L"",3,28,190,308,112,combo);
        SendMessage(mode,CB_ADDSTRING,0,LPARAM(L"无边框全屏 · 人物细节"));
        SendMessage(mode,CB_ADDSTRING,0,LPARAM(L"无边框全屏 · 时域稳定（实验）"));
        SendMessage(mode,CB_SETCURSEL,0,0);
        cap=control(L"COMBOBOX",L"",9,346,190,182,174,combo);
        for(auto label:{L"跟随输入 · 不限帧",L"输出上限 60 FPS",L"输出上限 48 FPS",L"输出上限 30 FPS"})
            SendMessage(cap,CB_ADDSTRING,0,LPARAM(label));
        SendMessage(cap,CB_SETCURSEL,0,0);
        status=control(L"STATIC",L"",4,28,247,500,26,SS_NOPREFIX);
        details=control(L"STATIC",L"游戏选窗口模式，织光会裁掉标题栏。退出放大后仍保留原窗口。",5,28,278,500,48,SS_NOPREFIX);
        startButton=control(L"BUTTON",L"启动并切回游戏",6,28,339,342,48,BS_OWNERDRAW|WS_TABSTOP);
        control(L"BUTTON",L"退出",7,382,339,146,48,BS_OWNERDRAW|WS_TABSTOP);
        control(L"STATIC",L"Ctrl + Alt    F7 监测    F8 全屏    F9 预览    F10 退出",0,28,408,507,35);
        refresh();
        for(int k=0;k<4;k++)if(!RegisterHotKey(h,k+1,MOD_CONTROL|MOD_ALT|MOD_NOREPEAT,k==3?VK_F7:VK_F8+k))
            SetWindowText(details,L"部分快捷键已被占用，可用界面操作。Alt + Tab 切回这里可停止。");
    }
    void stop(const wchar_t* reason){
        live.reset();previous.reset();selected={};
        CancelWaitableTimer(timer);
        SetWindowText(startButton,L"启动并切回游戏");
        SetWindowText(status,reason);
        EnableWindow(list,TRUE);EnableWindow(mode,TRUE);EnableWindow(cap,TRUE);EnableWindow(GetDlgItem(window,2),TRUE);
    }
    void begin(Choice c,Filter outputMode){
        if(selected.handle){stop(L"已停止");return;}
        DWORD pid{};GetWindowThreadProcessId(c.handle,&pid);
        if(!pid||pid!=c.pid||pid==GetCurrentProcessId()) {refresh();return;}
        selected=c;filter=outputMode;
        pauses=resizes=burst=0;resumeAt=0;
        lostFocus=unstable=0;retries=0;
        EnableWindow(list,FALSE);EnableWindow(mode,FALSE);EnableWindow(cap,FALSE);EnableWindow(GetDlgItem(window,2),FALSE);
        SetWindowText(startButton,L"停止处理");
        SetWindowText(status,L"等待游戏进入前台");
        SetWindowText(details,L"切回游戏后自动运行。切出时暂停，不会捕获其他窗口。");
        if(IsIconic(c.handle))ShowWindowAsync(c.handle,SW_RESTORE);
        SetForegroundWindow(c.handle);
        int hz=selectedRate();
        uncapped=hz==0;
        period=uncapped?std::chrono::milliseconds(16):std::chrono::nanoseconds(1000000000/hz);
        next=Clock::now();
        schedule();
    }
    void update(bool timerWake){
        HWND h=selected.handle;
        if(!h)return;
        DWORD pid=0;GetWindowThreadProcessId(h,&pid);
        if(pid!=selected.pid||!IsWindowVisible(h)){stop(L"目标已关闭或隐藏，请刷新");return;}
        auto now=GetTickCount64();
        auto foreground=GetForegroundWindow();
        if(previous && now>=holdUntil)previous.reset();
        bool minimized=IsIconic(h);
        if(!foreground && live && !minimized)return;
        if(!focusReady(foreground==h && !minimized,minimized || foreground==window,now)){
            if(resumeAt>now && (live || previous)){
                if(!burst || now-burstStart>5000){burst=0;burstStart=now;}
                if(++burst>=3){
                    stop(L"游戏连续失焦，已停止自动恢复");
                    SetWindowText(details,L"请检查鼠标是否点到原窗口外，或其他程序是否抢占焦点。");
                    return;
                }
                live.reset();previous.reset();pauses++;
                wchar_t note[128];
                swprintf(note,128,L"暂停  ·  失焦 %u 次，尺寸重建 %u 次",pauses,resizes);
                SetWindowText(status,note);
            }
            return;
        }
        if(unstable){
            RECT current{};GetWindowRect(h,&current);
            if(!EqualRect(&current,&pending)){pending=current;unstable=now;}
            if(now-unstable<300)return;
            unstable=0;
        }
        if(live && GetTickCount64()>=nextDisplayCheck){
            nextDisplayCheck=GetTickCount64()+250;
            if(live->displayChanged()){deferResize();return;}
        }
        if(!live){
            live=std::make_unique<Live>();live->start(h,filter,false,false,uncapped);
            if(uncapped)period=std::chrono::milliseconds(live->arrival?32:4);
            last=GetTickCount64();waiting=false;
            SetWindowText(status,L"正在等待第一帧");
        }
        int old=live->frames;
        // In event mode a timer checks focus and window state, not the frame pool.
        bool watchdog=timerWake && uncapped && live->arrival && live->frames && now-last<100;
        if(!watchdog && !live->tick()){deferResize();return;}
        trackOutput(old!=live->frames,GetTickCount64());
        if(!watchdog && live->frames && filter!=Filter::Preview)live->updateMarker();
        if(monitoring && live->frames)live->showStats(GetTickCount64());
        if(!old && live->frames){
            previous.reset();
            wchar_t info[200];
            const wchar_t* kind=live->outputW==live->content.Width && live->outputH==live->content.Height?
                L"同尺寸轻锐化":live->outputW>live->content.Width?(filter==Filter::History?L"时域稳定":filter==Filter::Fine?L"人物细节":filter==Filter::Adaptive?L"边缘自适应":filter==Filter::Boost?L"细节增强":filter==Filter::Cubic?L"清晰放大":L"轻量放大"):L"缩小显示";
            swprintf(info,200,L"最近捕获  %d × %d    →    %d × %d    ·    %ls",live->content.Width,
                live->content.Height,live->outputW,live->outputH,kind);
            SetWindowText(details,info);
            swprintf(info,200,L"运行中  ·  失焦 %u 次，尺寸重建 %u 次",pauses,resizes);
            SetWindowText(status,info);
        }
    }
    void trackOutput(bool presented,ULONGLONG now){
        if(presented){
            last=now;
            if(waiting)SetWindowText(status,L"运行中");
            waiting=false;
        }else if(!waiting && now-last>3000){
            waiting=true;
            SetWindowText(status,L"等待游戏恢复画面 · Ctrl + Alt + F8 停止");
        }
    }
};
inline LRESULT CALLBACK panelProc(HWND h,UINT msg,WPARAM wp,LPARAM lp){
    auto p=reinterpret_cast<Panel*>(GetWindowLongPtr(h,GWLP_USERDATA));
    if(msg==WM_CREATE){
        p=static_cast<Panel*>(reinterpret_cast<CREATESTRUCT*>(lp)->lpCreateParams);
        SetWindowLongPtr(h,GWLP_USERDATA,LONG_PTR(p));p->init(h);return 0;
    }
    if(!p)return DefWindowProc(h,msg,wp,lp);
    switch(msg){
    case WM_DPICHANGED:
        p->layout(*reinterpret_cast<RECT*>(lp),HIWORD(wp));return 0;
    case WM_ENTERSIZEMOVE:p->moving=true;break;
    case WM_EXITSIZEMOVE:p->moving=false;p->fit();break;
    case WM_DISPLAYCHANGE:case WM_SETTINGCHANGE:
        if(!p->moving)p->fit();
        break;
    case WM_APP+1:
        try{p->update(wp!=0);}
        catch(HRESULT hr){
            wchar_t text[120];swprintf(text,120,L"捕获失败   ·   0x%08lX",hr);
            p->stop(text);SetWindowText(p->details,L"切换至无边框全屏后重试。受保护的游戏可能不允许捕获。");
        }
        return 0;
    case WM_COMMAND:
        if(LOWORD(wp)==8){
            p->monitoring=!p->monitoring;
            if(!p->monitoring && p->live)p->live->hud.reset();
            SetWindowText(GetDlgItem(h,8),p->monitoring?L"右上角性能监测  ·  开":L"右上角性能监测  ·  关");
            InvalidateRect(GetDlgItem(h,8),nullptr,TRUE);
        }
        if(LOWORD(wp)==7)DestroyWindow(h);
        if(LOWORD(wp)==2)p->refresh();
        if(LOWORD(wp)==6){
            int i=int(SendMessage(p->list,CB_GETCURSEL,0,0));
            if(p->selected.handle)p->stop(L"已停止");
            else if(i>=0 && i<int(p->choices.size()))p->begin(p->choices[i],p->chosen());
        }
        return 0;
    case WM_HOTKEY:{
        if(wp==4){SendMessage(h,WM_COMMAND,8,0);return 0;}
        if(wp==3){DestroyWindow(h);return 0;}
        if(p->selected.handle){p->stop(L"已停止");return 0;}
        HWND game=GetForegroundWindow();DWORD id{};GetWindowThreadProcessId(game,&id);
        if(game && game!=h && game!=GetShellWindow() && game!=GetDesktopWindow()){
            p->refresh();
            for(size_t i=0;i<p->choices.size();i++)if(p->choices[i].handle==game){
                SendMessage(p->list,CB_SETCURSEL,i,0);
                p->begin({game,id},wp==2?Filter::Preview:p->chosen());break;
            }
        }
        return 0;
    }
    case WM_CTLCOLORSTATIC:{
        HDC dc=HDC(wp);
        SetTextColor(dc,HWND(lp)==p->status?RGB(94,230,203):RGB(225,235,248));
        SetBkMode(dc,TRANSPARENT);return LRESULT(p->background);
    }
    case WM_MEASUREITEM:
        reinterpret_cast<MEASUREITEMSTRUCT*>(lp)->itemHeight=p->px(26);return TRUE;
    case WM_DRAWITEM:{
        auto d=reinterpret_cast<DRAWITEMSTRUCT*>(lp);
        if(d->CtlType==ODT_COMBOBOX){
            SetDCBrushColor(d->hDC,(d->itemState&ODS_SELECTED)?RGB(35,80,97):RGB(29,44,62));
            FillRect(d->hDC,&d->rcItem,HBRUSH(GetStockObject(DC_BRUSH)));
            if(d->itemID!=UINT(-1)){
                wchar_t text[256]{};
                SendMessage(d->hwndItem,CB_GETLBTEXT,d->itemID,LPARAM(text));
                SetTextColor(d->hDC,RGB(232,245,250));SetBkMode(d->hDC,TRANSPARENT);
                RECT r=d->rcItem;r.left+=p->px(7);
                DrawText(d->hDC,text,-1,&r,DT_END_ELLIPSIS|DT_NOPREFIX|DT_SINGLELINE|DT_VCENTER);
            }
            return TRUE;
        }
        bool primary=d->CtlID==6 || (d->CtlID==8 && p->monitoring);
        SetDCBrushColor(d->hDC,(d->itemState&ODS_SELECTED)?RGB(60,145,150):
            primary?RGB(94,230,203):RGB(43,60,82));
        FillRect(d->hDC,&d->rcItem,HBRUSH(GetStockObject(DC_BRUSH)));
        SetTextColor(d->hDC,primary?RGB(11,27,36):RGB(240,246,255));
        SetBkMode(d->hDC,TRANSPARENT);
        wchar_t text[80];GetWindowText(d->hwndItem,text,80);
        DrawText(d->hDC,text,-1,&d->rcItem,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
        if(d->itemState&ODS_FOCUS)DrawFocusRect(d->hDC,&d->rcItem);
        return TRUE;
    }
    case WM_DESTROY:p->live.reset();PostQuitMessage(0);return 0;
    }
    return DefWindowProc(h,msg,wp,lp);
}
int run(bool test){
    Panel p;
    WNDCLASS wc{};
    wc.lpfnWndProc=panelProc;wc.hInstance=GetModuleHandle(nullptr);
    if(!test && FindWindow(L"WeaveLivePanel",nullptr)){
        MessageBoxW(nullptr,L"已有织光面板运行。请先退出旧版，避免重复放大或快捷键冲突。",L"织光 Live",MB_OK|MB_ICONINFORMATION);
        return 0;
    }
    wc.hIcon=LoadIcon(wc.hInstance,MAKEINTRESOURCE(101));
    wc.hCursor=LoadCursor(nullptr,IDC_ARROW);wc.lpszClassName=L"WeaveLivePanel";
    wc.hbrBackground=p.background;
    if(!RegisterClass(&wc))return 1;
    p.dpi=GetDpiForSystem();
    RECT r{0,0,p.px(556),p.px(452)};
    DWORD style=WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX;
    AdjustWindowRectExForDpi(&r,style,FALSE,0,p.dpi);
    HWND h=CreateWindow(wc.lpszClassName,L"织光 Live 0.2",style,CW_USEDEFAULT,CW_USEDEFAULT,
        r.right-r.left,r.bottom-r.top,nullptr,nullptr,wc.hInstance,&p);
    if(!h)return 1;
    p.fit();
    if(test){
        bool ok=SendMessage(p.mode,CB_GETCOUNT,0,0)==2 && p.chosen()==Filter::Fine && SendMessage(p.cap,CB_GETCOUNT,0,0)==4 && p.selectedRate()==0 && p.startButton && p.status;
        SendMessage(h,WM_COMMAND,8,0);
        ok=ok && p.monitoring;
        SendMessage(h,WM_HOTKEY,4,0);
        ok=ok && !p.monitoring;
        SendMessage(h,WM_COMMAND,2,0);
        SendMessage(p.list,CB_RESETCONTENT,0,0);
        SendMessage(p.list,CB_ADDSTRING,0,LPARAM(L"游戏示例  ·  无边框全屏"));
        SendMessage(p.list,CB_SETCURSEL,0,0);
        ok=ok && SendMessage(p.list,CB_GETCURSEL,0,0)==0;
        SendMessage(p.mode,CB_SETCURSEL,1,0);
        ok=ok && p.chosen()==Filter::History;
        std::vector<RECT> screens;
        EnumDisplayMonitors(nullptr,nullptr,[](HMONITOR monitor,HDC,LPRECT,LPARAM arg)->BOOL{
            MONITORINFO info{sizeof(info)};GetMonitorInfo(monitor,&info);
            reinterpret_cast<std::vector<RECT>*>(arg)->push_back(info.rcWork);return TRUE;
        },LPARAM(&screens));
        if(!screens.empty())screens.push_back(screens.front());
        for(auto work:screens){
            SetWindowPos(h,nullptr,work.left+40,work.top+40,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
            SendMessage(h,WM_EXITSIZEMOVE,0,0);
            RECT bounds{},client{};GetWindowRect(h,&bounds);GetClientRect(h,&client);
            ok=ok && bounds.left>=work.left && bounds.top>=work.top &&
               bounds.right<=work.right && bounds.bottom<=work.bottom &&
               client.right==p.px(556) && client.bottom==p.px(452);
            for(auto slot:p.slots){
                RECT c{};GetWindowRect(slot.child,&c);MapWindowPoints(nullptr,h,(POINT*)&c,2);
                ok=ok && c.left>=0 && c.top>=0 && c.right<=client.right && c.bottom<=client.bottom;
            }
            ok=ok && p.chosen()==Filter::History;
            printf("origin=%ld,%ld dpi=%u client=%ldx%ld controls=%zu ok=%d\n",
                work.left,work.top,GetDpiForWindow(h),client.right,client.bottom,p.slots.size(),int(ok));
        }
        for(int i=0;i<20;i++){
            ULONGLONG t=1000+200*i;
            ok=ok && !p.focusReady(false,false,t) && !p.focusReady(false,false,t+150)
                && p.focusReady(true,false,t+160);
        }
        ok=ok && !p.focusReady(false,false,6000) && !p.focusReady(false,false,6200)
            && !p.focusReady(true,false,6300) && p.focusReady(true,false,6550);
        printf("focus_debounce=%d\n",int(ok));
        RECT src{-2600,40,-40,1480},dst{-3840,0,0,2160};
        auto first=mapHotspot({-2600,40},src,dst),center=mapHotspot({-1320,760},src,dst),
             last=mapHotspot({-41,1479},src,dst);
        ok=ok && first.x==-3840 && first.y==0 && center.x==-1920 && center.y==1080 && last.x==-1 && last.y==2159;
        p.period=std::chrono::nanoseconds(1000000000/60);p.next=Panel::Clock::now();
        auto t0=p.next;
        for(int i=0;i<30;i++){p.schedule();ok=ok && WaitForSingleObject(p.timer,200)==WAIT_OBJECT_0;}
        printf("map_and_timer=%d ticks=30 elapsed_ms=%lld\n",int(ok),(long long)std::chrono::duration_cast<std::chrono::milliseconds>(Panel::Clock::now()-t0).count());
        p.selected.handle=h;
        p.trackOutput(true,1000);
        p.trackOutput(false,11000);
        ok=ok && p.waiting && p.selected.handle==h;
        p.trackOutput(true,11020);
        ok=ok && !p.waiting && p.selected.handle==h;
        printf("loading_resume=%d\n",int(ok));
        for(int i=0;i<5;i++)p.deferResize();
        ok=ok && !p.selected.handle;
        SendMessage(h,WM_COMMAND,7,0);
        return ok && !IsWindow(h)?0:3;
    }
    ShowWindow(h,SW_SHOW);
    MSG msg;
    for(;;){
        if(p.selected.handle){
            HANDLE waits[]{p.timer,nullptr};
            bool slotWait=p.live && p.live->waitingSlot;
            if(slotWait)waits[1]=p.live->slot;
            else if(p.live && (p.uncapped || p.live->empty) && p.live->arrival)waits[1]=p.live->arrival->ready;
            DWORD count=waits[1]?2:1;
            DWORD result=MsgWaitForMultipleObjectsEx(count,waits,INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
            if(result<count){
                auto wake=Panel::Clock::now();
                if(slotWait && result==WAIT_OBJECT_0+1){
                    p.live->hasSlot=true;
                    p.live->waitingSlot=false;
                }
                if(p.live)p.live->empty=false;
                SendMessage(h,WM_APP+1,result==WAIT_OBJECT_0,0);
                if(p.selected.handle){
                    if(result==WAIT_OBJECT_0)p.schedule();
                    else if(!p.uncapped && p.live && !p.live->empty && !p.live->waitingSlot){
                        // Rephase to a late source without submitting two frames back to back.
                        p.next=std::max(p.next-p.period,wake-p.period/4);
                        p.schedule();
                    }
                }
            }else if(result==WAIT_FAILED)p.stop(L"输出计时失败");
        }
        if(!PeekMessage(&msg,nullptr,0,0,PM_REMOVE)){
            if(!p.selected.handle)WaitMessage();
            continue;
        }
        if(msg.message==WM_QUIT)break;
        if(!IsDialogMessage(h,&msg)){TranslateMessage(&msg);DispatchMessage(&msg);}
    }
    return 0;
}
