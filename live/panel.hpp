#pragma once
#include <vector>
#include <chrono>

struct Choice {
    HWND handle; DWORD pid;
    bool operator==(const Choice&) const = default;
};
struct Candidate : Choice {
    std::wstring name;
    bool operator==(const Candidate&) const = default;
};
struct Panel {
    HWND window{},list{},startButton{},status{},details{},mode{},cap{};
    using Clock=std::chrono::steady_clock;
    HANDLE timer=CreateWaitableTimerExW(nullptr,nullptr,2,TIMER_ALL_ACCESS);
    Clock::time_point next{};
    std::chrono::nanoseconds period{};
    bool waiting=false,uncapped=true;
    int selectedRate()const{
        constexpr int rates[]{0,60,48,30};
        const auto index=SendMessage(cap,CB_GETCURSEL,0,0);
        return index>=0 && size_t(index)<std::size(rates)?rates[index]:rates[0];
    }
    int selectedPath()const{
        auto index=SendMessage(mode,CB_GETCURSEL,0,0);
        return index==4?2:index==3?1:0;
    }
    Filter chosen()const{auto i=SendMessage(mode,CB_GETCURSEL,0,0);return i>=2?Filter::Light:i==1?Filter::History:Filter::Fine;}
    void schedule(){
        auto now=Clock::now();
        next+=period;
        if(next<=now)next=now+period;
        LARGE_INTEGER due{};
        due.QuadPart=-std::max<long long>(1,std::chrono::duration_cast<std::chrono::nanoseconds>(next-now).count()/100);
        if(!SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE))stop(L"无法启动输出定时器");
    }
    std::vector<Candidate> choices;
    Choice manual{};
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
    FrameStats sessionStats;
    void collectStats(){
        if(live)sessionStats.merge(live->snapshot());
    }
    void deferResize(){
        collectStats();
        if(live && live->frames && !live->displayChanged()){
            live->retire(true);
            if(live->hud)live->hud->draw(L"Loading ...");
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
    HBRUSH background=CreateSolidBrush(RGB(16,23,36));
    ~Panel(){if(timer)CloseHandle(timer);DeleteObject(body);DeleteObject(heading);DeleteObject(background);}
    int px(int v)const{return MulDiv(v,dpi,96);}
    HWND control(const wchar_t* type,const wchar_t* text,int id,int x,int y,int w,int h,DWORD style=0){
        x+=196;
        auto c=CreateWindowEx(0,type,text,WS_CHILD|WS_VISIBLE|style,px(x),px(y),px(w),px(h),window,
            reinterpret_cast<HMENU>(INT_PTR(id)),GetModuleHandle(nullptr),nullptr);
        slots.push_back({c,x,y,w,h});
        return c;
    }
    static BOOL CALLBACK collect(HWND h,LPARAM param){
        auto& found=*reinterpret_cast<std::vector<Candidate>*>(param);
        DWORD pid=0;GetWindowThreadProcessId(h,&pid);
        if(!IsWindowVisible(h)||pid==GetCurrentProcessId()||h==GetShellWindow()||
           (GetWindowLongPtr(h,GWL_EXSTYLE)&WS_EX_TOOLWINDOW))return TRUE;
        wchar_t name[256]{};
        if(GetWindowText(h,name,256)>0)found.push_back({{h,pid},name});
        return TRUE;
    }
    static bool gameLike(const Candidate& c){
        wchar_t type[128]{};
        GetClassNameW(c.handle,type,128);
        return !wcscmp(type,L"UnrealWindow") || !wcscmp(type,L"UnityWndClass") ||
            !wcscmp(type,L"Valve001") || !wcscmp(type,L"SDL_app") || !wcscmp(type,L"GLFW30");
    }
    void refresh(){
        std::vector<Candidate> found;
        EnumWindows(collect,LPARAM(&found));
        int pick=-1;
        bool pinned=false;
        for(int i=0;i<int(found.size());++i){
            const Choice& id=found[i];
            if(id==manual){pick=i;pinned=true;break;}
            if(gameLike(found[i]) && (pick<0 || id.handle==GetForegroundWindow()))pick=i;
        }
        if(!pinned)manual={};
        int old=int(SendMessage(list,CB_GETCURSEL,0,0));
        const bool valid=old>=0 && size_t(old)<choices.size();
        bool changed=!valid?pick>=0:pick<0 || choices[old].handle!=found[pick].handle;
        if(found!=choices){
            choices=std::move(found);
            SendMessage(list,WM_SETREDRAW,FALSE,0);
            SendMessage(list,CB_RESETCONTENT,0,0);
            for(auto& c:choices)SendMessage(list,CB_ADDSTRING,0,LPARAM(c.name.c_str()));
            SendMessage(list,CB_SETCURSEL,pick,0);
            SendMessage(list,WM_SETREDRAW,TRUE,0);
            InvalidateRect(list,nullptr,TRUE);
        }else if(old!=pick)SendMessage(list,CB_SETCURSEL,pick,0);
        if(changed || !GetWindowTextLength(status))
            SetWindowText(status,pick<0?L"正在检测游戏，也可以手动选择窗口":L"已检测到游戏，请确认后启动");
        EnableWindow(startButton,pick>=0);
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
        dpi=std::max(1,std::min({screenDpi,int((work.right-work.left-bw)*96/752),
            int((work.bottom-work.top-bh)*96/452)}));
        int w=px(752)+bw,h=px(452)+bh;
        if(!moving){
            pos.left=std::clamp(pos.left,work.left,std::max(work.left,work.right-w));
            pos.top=std::clamp(pos.top,work.top,std::max(work.top,work.bottom-h));
        }
        SetWindowPos(window,nullptr,pos.left,pos.top,w,h,SWP_NOZORDER|SWP_NOACTIVATE);
        HFONT oldBody=body,oldHeading=heading;
        auto font=[&](int height,int weight){return CreateFont(-px(height),0,0,0,weight,0,0,0,
            DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Microsoft YaHei UI");};
        body=font(14,400);heading=font(27,700);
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
        title=control(L"STATIC",L"游戏超分",0,28,18,208,39);
        control(L"STATIC",L"无边框全屏   /   SDR",0,30,58,224,22);
        control(L"STATIC",L"游戏窗口",0,28,96,160,22);
        list=control(L"COMBOBOX",L"",1,28,122,500,290,CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS|WS_VSCROLL|WS_TABSTOP);
        control(L"STATIC",L"自动检测",2,428,96,100,22,SS_RIGHT);
        control(L"STATIC",L"画质模式",0,28,171,180,22);
        control(L"STATIC",L"输出帧率",0,346,171,180,22);
        DWORD combo=CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS|WS_TABSTOP;
        mode=control(L"COMBOBOX",L"",3,28,196,308,210,combo);
        SendMessage(mode,CB_ADDSTRING,0,LPARAM(L"人物细节 · 动态轮廓"));
        SendMessage(mode,CB_ADDSTRING,0,LPARAM(L"5C 时域重建（测试）"));
        SendMessage(mode,CB_ADDSTRING,0,LPARAM(L"轻量纹理 · FAST（推荐）"));
        SendMessage(mode,CB_ADDSTRING,0,LPARAM(L"基础重建 · 1.5×  BASE"));
        SendMessage(mode,CB_ADDSTRING,0,LPARAM(L"边缘重建 · EDGE（高负载）"));
        SendMessage(mode,CB_SETCURSEL,2,0);
        cap=control(L"COMBOBOX",L"",9,346,196,182,174,combo);
        for(auto label:{L"跟随输入 · 不限帧",L"输出上限 60 FPS",L"输出上限 48 FPS",L"输出上限 30 FPS"})
            SendMessage(cap,CB_ADDSTRING,0,LPARAM(label));
        SendMessage(cap,CB_SETCURSEL,0,0);
        control(L"BUTTON",L"右上角性能监测  ·  关",8,316,29,212,36,BS_OWNERDRAW|WS_TABSTOP);
        status=control(L"STATIC",L"",4,28,251,500,30,SS_NOPREFIX);
        details=control(L"STATIC",L"窗口模式，建议 2560 × 1440 输入、4K 输出。\n默认使用 FAST，不限帧。显卡满载时请保持此模式。",5,28,287,500,44,SS_NOPREFIX);
        startButton=control(L"BUTTON",L"启动并切回游戏",6,28,339,342,48,BS_OWNERDRAW|WS_TABSTOP);
        control(L"BUTTON",L"退出",7,382,339,146,48,BS_OWNERDRAW|WS_TABSTOP);
        control(L"STATIC",L"切出时暂停。按 Ctrl + Alt + F7 查看实际生效的模式。",0,28,408,507,35);
        refresh();
        SetTimer(h,21,1500,nullptr);
        for(int k=0;k<4;k++)if(!RegisterHotKey(h,k+1,MOD_CONTROL|MOD_ALT|MOD_NOREPEAT,k==3?VK_F7:VK_F8+k))
            SetWindowText(details,L"部分快捷键已被占用，可用界面操作。Alt + Tab 切回这里可停止。");
    }
    void stop(const wchar_t* reason){
        collectStats();
        if(!wcscmp(reason,L"已停止")){
            wchar_t info[160]{};
            sessionStats.describe(info);
            SetWindowText(details,info);
        }
        live.reset();previous.reset();selected={};
        CancelWaitableTimer(timer);
        SetWindowText(startButton,L"启动并切回游戏");
        if(!wcscmp(reason,L"已停止") && sessionStats.count){
            wchar_t summary[128]{};
            swprintf(summary,128,L"已停止  ·  通知晚 %u    等槽 %u    ≥1 秒 %u    合并 %u",
                     sessionStats.lateNotice,sessionStats.lateSlot,sessionStats.pauses,sessionStats.merged);
            SetWindowText(status,summary);
        }else SetWindowText(status,reason);
        EnableWindow(list,TRUE);EnableWindow(mode,TRUE);EnableWindow(cap,TRUE);EnableWindow(GetDlgItem(window,2),TRUE);
    }
    void begin(Choice c,Filter outputMode){
        if(selected.handle){stop(L"已停止");return;}
        DWORD pid{};GetWindowThreadProcessId(c.handle,&pid);
        if(!pid||pid!=c.pid||pid==GetCurrentProcessId()) {refresh();return;}
        EnableWindow(startButton,TRUE);
        sessionStats={};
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
        if(pid!=selected.pid||!IsWindowVisible(h)){stop(L"目标已关闭，正在检测游戏");return;}
        auto now=GetTickCount64();
        auto foreground=GetForegroundWindow();
        if(previous && now>=holdUntil)previous.reset();
        bool minimized=IsIconic(h);
        // A transient null foreground must also restore the cursor and start focus debounce.
        if(!focusReady(foreground==h && !minimized,minimized || foreground==window,now)){
            if(live)live->releaseMarker();
            if(resumeAt>now && (live || previous)){
                if(!burst || now-burstStart>5000){burst=0;burstStart=now;}
                if(++burst>=3){
                    stop(L"游戏连续失焦，已停止自动恢复");
                    SetWindowText(details,L"请检查鼠标是否点到原窗口外，或其他程序是否抢占焦点。");
                    return;
                }
                collectStats();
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
            live=std::make_unique<Live>();
            live->requestedPath=selectedPath();
            live->start(h,filter,false,false,uncapped);
            if(uncapped)period=std::chrono::milliseconds(live->arrival?32:4);
            last=GetTickCount64();waiting=false;
            SetWindowText(status,L"正在等待第一帧");
        }
        int old=live->frames;
        // In event mode a timer checks focus and window state, not the frame pool.
        bool watchdog=timerWake && uncapped && live->arrival && live->frames && now-last<100;
        if(!watchdog && !live->tick()){deferResize();return;}
        trackOutput(old!=live->frames,GetTickCount64());
        if(live->frames && filter!=Filter::Preview)live->updateMarker();
        if(monitoring && live->frames)live->showStats(GetTickCount64());
        if(!old && live->frames){
            previous.reset();
            wchar_t info[200];
            const wchar_t* kind=live->outputW==live->content.Width && live->outputH==live->content.Height?
                L"同尺寸轻锐化":live->outputW>live->content.Width?(filter==Filter::History?L"时域稳定":live->activePath==2?L"边缘重建 EDGE":live->activePath==1?L"基础重建 BASE":live->activePath==0?L"轻量纹理 FAST":live->light?L"兼容模式 STD":(filter==Filter::Light || filter==Filter::Fine)?L"人物细节 · 动态轮廓":filter==Filter::Adaptive?L"边缘自适应":filter==Filter::Boost?L"细节增强":filter==Filter::Cubic?L"清晰放大":L"轻量放大"):L"缩小显示";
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
    case WM_TIMER:
        if(wp==21 && !p->selected.handle && !SendMessage(p->list,CB_GETDROPPEDSTATE,0,0))p->refresh();
        return 0;
    case WM_COMMAND:
        if(LOWORD(wp)==8){
            p->monitoring=!p->monitoring;
            if(!p->monitoring && p->previous)p->previous->hud.reset();
            if(!p->monitoring && p->live)p->live->hud.reset();
            SetWindowText(GetDlgItem(h,8),p->monitoring?L"右上角性能监测  ·  开":L"右上角性能监测  ·  关");
            InvalidateRect(GetDlgItem(h,8),nullptr,TRUE);
        }
        if(LOWORD(wp)==7)DestroyWindow(h);
        if(LOWORD(wp)==1 && HIWORD(wp)==CBN_SELENDOK){
            int i=int(SendMessage(p->list,CB_GETCURSEL,0,0));
            if(i>=0 && size_t(i)<p->choices.size()){
                p->manual=p->choices[i];
                EnableWindow(p->startButton,TRUE);
                SetWindowText(p->status,L"已手动选择窗口");
            }
        }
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
    case WM_PAINT:{
        PAINTSTRUCT paint{};
        HDC dc=BeginPaint(h,&paint);
        auto pen=SelectObject(dc,GetStockObject(DC_PEN));
        RECT rail{0,0,p->px(196),p->px(452)};
        SetDCBrushColor(dc,RGB(9,30,40));
        FillRect(dc,&rail,HBRUSH(GetStockObject(DC_BRUSH)));
        SetBkMode(dc,TRANSPARENT);
        auto font=SelectObject(dc,p->heading);
        auto label=[&](int x,int y,const wchar_t* text,COLORREF color){
            SetTextColor(dc,color);
            TextOut(dc,p->px(x),p->px(y),text,lstrlenW(text));
        };
        label(22,22,L"织光",RGB(240,255,252));
        SelectObject(dc,p->body);
        label(24,62,L"L U M A W E A V E",RGB(119,224,204));
        for(int i=0;i<29;i++){
            SetDCPenColor(dc,RGB(56+3*i,225-3*i,188+2*i));
            POINT curve[]={{0,p->px(146+i*2)},
                {p->px(65),p->px(45+i*6)},{p->px(128),p->px(295-i*6)},
                {p->px(195),p->px(146-i)}};
            PolyBezier(dc,curve,4);
        }
        label(24,254,L"Ctrl  +  Alt  +",RGB(152,188,198));
        const wchar_t* keys[]={L"F7",L"F8",L"F9",L"F10"};
        const wchar_t* actions[]={L"性能监测",L"全屏切换",L"预览",L"退出织光"};
        for(int i=0;i<4;i++){
            label(24,291+34*i,keys[i],RGB(118,237,209));
            label(75,291+34*i,actions[i],RGB(238,248,249));
        }
        SelectObject(dc,font);
        SetDCPenColor(dc,RGB(46,63,79));
        for(int y:{86,241,398}){
            MoveToEx(dc,p->px(224),p->px(y),nullptr);
            LineTo(dc,p->px(724),p->px(y));
        }
        SelectObject(dc,pen);
        EndPaint(h,&paint);
        return 0;
    }
    case WM_CTLCOLORSTATIC:{
        HDC dc=HDC(wp);
        SetTextColor(dc,HWND(lp)==p->status?RGB(108,232,208):HWND(lp)==p->title?RGB(239,247,255):RGB(180,197,215));
        SetBkMode(dc,TRANSPARENT);return LRESULT(p->background);
    }
    case WM_MEASUREITEM:
        reinterpret_cast<MEASUREITEMSTRUCT*>(lp)->itemHeight=p->px(26);return TRUE;
    case WM_DRAWITEM:{
        auto d=reinterpret_cast<DRAWITEMSTRUCT*>(lp);
        if(d->CtlType==ODT_COMBOBOX){
            SetDCBrushColor(d->hDC,(d->itemState&ODS_SELECTED)?RGB(31,87,90):RGB(35,48,67));
            FillRect(d->hDC,&d->rcItem,HBRUSH(GetStockObject(DC_BRUSH)));
            if(d->itemID!=UINT(-1)){
                wchar_t text[256]{};
                SendMessage(d->hwndItem,CB_GETLBTEXT,d->itemID,LPARAM(text));
                SetTextColor(d->hDC,RGB(230,241,253));SetBkMode(d->hDC,TRANSPARENT);
                RECT r=d->rcItem;r.left+=p->px(7);
                DrawText(d->hDC,text,-1,&r,DT_END_ELLIPSIS|DT_NOPREFIX|DT_SINGLELINE|DT_VCENTER);
            }
            return TRUE;
        }
        bool primary=d->CtlID==6;
        bool active=d->CtlID==8 && p->monitoring;
        HDC dc=d->hDC;
        RECT r=d->rcItem;
        FillRect(dc,&r,p->background);
        auto brush=SelectObject(dc,GetStockObject(DC_BRUSH));
        auto pen=SelectObject(dc,GetStockObject(NULL_PEN));
        SetDCBrushColor(dc,(d->itemState&ODS_SELECTED)?RGB(84,151,148):
            primary?(p->selected.handle?RGB(166,58,46):RGB(12,117,103)):
            active?RGB(39,78,78):RGB(37,52,73));
        RoundRect(dc,r.left,r.top,r.right,r.bottom,p->px(16),p->px(16));
        SelectObject(dc,brush);
        SelectObject(dc,pen);
        SetTextColor(dc,(d->itemState&ODS_DISABLED)?RGB(140,146,169):
            primary?RGB(255,255,255):active?RGB(128,246,218):RGB(230,240,251));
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
    RECT r{0,0,p.px(752),p.px(452)};
    DWORD style=WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX;
    AdjustWindowRectExForDpi(&r,style,FALSE,0,p.dpi);
    HWND h=CreateWindow(wc.lpszClassName,L"织光 Live · 开发版",style,CW_USEDEFAULT,CW_USEDEFAULT,
        r.right-r.left,r.bottom-r.top,nullptr,nullptr,wc.hInstance,&p);
    if(!h)return 1;
    BOOL dark=TRUE;
    DwmSetWindowAttribute(h,20,&dark,sizeof(dark));
    p.fit();
    if(test){
        bool ok=SendMessage(p.mode,CB_GETCOUNT,0,0)==5 && SendMessage(p.mode,CB_GETCURSEL,0,0)==2 && p.selectedPath()==0 && p.chosen()==Filter::Light && SendMessage(p.cap,CB_GETCOUNT,0,0)==4 && p.selectedRate()==0 && p.startButton && p.status;
        SendMessage(p.cap,CB_SETCURSEL,WPARAM(-1),0);
        ok=ok && p.selectedRate()==0;
        for(int i=3;i>=0;--i){
            SendMessage(p.cap,CB_SETCURSEL,i,0);
            ok=ok && p.selectedRate()==(i==3?30:i==2?48:i==1?60:0);
        }
        SendMessage(h,WM_COMMAND,8,0);
        ok=ok && p.monitoring;
        SendMessage(h,WM_HOTKEY,4,0);
        ok=ok && !p.monitoring;
        SendMessage(h,WM_TIMER,21,0);
        SendMessage(p.list,CB_RESETCONTENT,0,0);
        SendMessage(p.list,CB_ADDSTRING,0,LPARAM(L"游戏示例  ·  无边框全屏"));
        SendMessage(p.list,CB_SETCURSEL,0,0);
        ok=ok && SendMessage(p.list,CB_GETCURSEL,0,0)==0;
        SendMessage(p.mode,CB_SETCURSEL,4,0);ok=ok && p.chosen()==Filter::Light && p.selectedPath()==2;
        SendMessage(p.mode,CB_SETCURSEL,3,0);ok=ok && p.chosen()==Filter::Light && p.selectedPath()==1;
        SendMessage(p.mode,CB_SETCURSEL,2,0);ok=ok && p.chosen()==Filter::Light;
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
               client.right==p.px(752) && client.bottom==p.px(452);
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
