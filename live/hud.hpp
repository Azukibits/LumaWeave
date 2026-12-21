#pragma once
#include <atomic>
#include <thread>

// NVML is supplied by the NVIDIA driver. Do not start another process per sample.
struct Sensors {
    std::atomic<int> cpu{-1},gpu{-1},watts{-1},temperature{-1},vram{-1};
    HANDLE done=CreateEvent(nullptr,TRUE,FALSE,nullptr);
    std::thread worker;
    Sensors():worker([this]{sample();}){}
    ~Sensors(){SetEvent(done);worker.join();CloseHandle(done);}
    void sample(){
        HMODULE lib=LoadLibraryExW(L"nvml.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        auto symbol=[&](const char* name){return lib?GetProcAddress(lib,name):nullptr;};
        using NoArgs=int(*)();
        auto init=NoArgs(symbol("nvmlInit_v2"));
        auto shutdown=NoArgs(symbol("nvmlShutdown"));
        auto getDevice=reinterpret_cast<int(*)(unsigned,void**)>(symbol("nvmlDeviceGetHandleByIndex_v2"));
        struct Usage{unsigned gpu,memory;};
        auto util=reinterpret_cast<int(*)(void*,Usage*)>(symbol("nvmlDeviceGetUtilizationRates"));
        struct Memory{unsigned long long total,free,used;};
        auto memory=reinterpret_cast<int(*)(void*,Memory*)>(symbol("nvmlDeviceGetMemoryInfo"));
        auto power=reinterpret_cast<int(*)(void*,unsigned*)>(symbol("nvmlDeviceGetPowerUsage"));
        auto temp=reinterpret_cast<int(*)(void*,unsigned,unsigned*)>(symbol("nvmlDeviceGetTemperature"));
        void* dev=nullptr;
        bool ready=init && shutdown && init()==0;
        if(ready && getDevice && getDevice(0,&dev)!=0)dev=nullptr;
        auto ticks=[](FILETIME f){return (ULONGLONG(f.dwHighDateTime)<<32)|f.dwLowDateTime;};
        ULONGLONG prev=0,prevIdle=0;
        do{
            FILETIME idle,k,u;
            if(GetSystemTimes(&idle,&k,&u)){
                auto all=ticks(k)+ticks(u);
                if(prev && all>prev)cpu=std::clamp(100-int(100*(ticks(idle)-prevIdle)/(all-prev)),0,100);
                prev=all;prevIdle=ticks(idle);
            }
            Usage load{};unsigned mw=0,c=0;
            Memory mem{};
            vram=dev && memory && memory(dev,&mem)==0?int(mem.used>>20):-1;
            gpu=dev && util && util(dev,&load)==0?int(load.gpu):-1;
            watts=dev && power && power(dev,&mw)==0?int((mw+500)/1000):-1;
            temperature=dev && temp && temp(dev,0,&c)==0?int(c):-1;
        }while(WaitForSingleObject(done,1000)==WAIT_TIMEOUT);
        if(ready)shutdown();
        if(lib)FreeLibrary(lib);
    }
};

struct Hud {
    Sensors sensors;
    HWND window{};
    HFONT font{};
    ULONGLONG since=0;
    int count=0,captured=0,waits=0;
    ~Hud(){if(window)DestroyWindow(window);DeleteObject(font);}
    int transparent=0,ink=0;
    void draw(const wchar_t* line){
        SetWindowText(window,line);
        RECT r{};GetClientRect(window,&r);
        const int w=r.right,h=r.bottom;
        HDC dc=CreateCompatibleDC(nullptr);
        BITMAPINFO bi{};
        bi.bmiHeader={sizeof(BITMAPINFOHEADER),w,-h,1,32,BI_RGB};
        DWORD* pixels=nullptr;
        HBITMAP bitmap=CreateDIBSection(dc,&bi,DIB_RGB_COLORS,reinterpret_cast<void**>(&pixels),nullptr,0);
        if(!bitmap){DeleteDC(dc);return;}
        std::fill_n(pixels,w*h,0u);
        auto old=SelectObject(dc,bitmap);
        SelectObject(dc,font);
        SetBkMode(dc,TRANSPARENT);
        SetTextColor(dc,RGB(255,255,255));
        r.right-=3;
        DrawText(dc,line,-1,&r,DT_SINGLELINE|DT_RIGHT|DT_VCENTER|DT_NOPREFIX);
        GdiFlush();
        // Grayscale glyph coverage becomes premultiplied white with a one-pixel dark outline.
        std::vector<BYTE> mask(w*h);
        for(int i=0;i<w*h;i++)mask[i]=BYTE(pixels[i]);
        transparent=ink=0;
        for(int y=0;y<h;y++)for(int x=0;x<w;x++){
            int i=y*w+x;
            unsigned v=mask[i],alpha=v;
            for(int dy=std::max(0,y-1);dy<=std::min(h-1,y+1);dy++)
                for(int dx=std::max(0,x-1);dx<=std::min(w-1,x+1);dx++)
                    alpha=std::max(alpha,unsigned(mask[dy*w+dx]));
            pixels[i]=(alpha<<24)|(v*0x010101);
            transparent+=alpha==0;ink+=v>128;
        }
        POINT zero{};SIZE dims{w,h};
        BLENDFUNCTION blend{AC_SRC_OVER,0,255,AC_SRC_ALPHA};
        if(!UpdateLayeredWindow(window,nullptr,nullptr,&dims,dc,&zero,0,&blend,ULW_ALPHA))ink=0;
        SelectObject(dc,old);DeleteObject(bitmap);DeleteDC(dc);
    }
    void show(RECT area,int frames,ULONGLONG now,bool hidden=false,int arrivals=-1,int queued=0,int capGap=-1,int outGap=0,HWND owner=nullptr){
        if(!window){
            window=CreateWindowEx(WS_EX_NOACTIVATE|WS_EX_TRANSPARENT|WS_EX_LAYERED|WS_EX_TOOLWINDOW|WS_EX_TOPMOST,
                L"LumaSurface",L"",WS_POPUP,area.right-200,area.top+10,100,40,
                owner,nullptr,GetModuleHandle(nullptr),nullptr);
            if(!window)return;
            int dpi=GetDpiForWindow(window);
            font=CreateFont(-MulDiv(15,dpi,96),0,0,0,600,0,0,0,DEFAULT_CHARSET,0,0,ANTIALIASED_QUALITY,0,L"Segoe UI");
            int width=std::min(int(area.right-area.left-24),MulDiv(940,dpi,96));
            SetWindowPos(window,HWND_TOPMOST,area.right-width-12,area.top+12,width,MulDiv(36,dpi,96),SWP_NOACTIVATE);
            since=now;count=frames;captured=arrivals;waits=queued;
            draw(L"LW   ...");
            if(!hidden)ShowWindow(window,SW_SHOWNOACTIVATE);
            return;
        }
        if(now-since<1000)return;
        auto value=[](int v,const wchar_t* unit){return v<0?std::wstring(L"--"):std::to_wstring(v)+unit;};
        int fps=int(((frames-count)*1000LL+(now-since)/2)/(now-since));
        int cap=arrivals<0?-1:int(((arrivals-captured)*1000LL+(now-since)/2)/(now-since));
        auto line=L"CAP "+value(cap,L"")+L"   LW "+value(fps,L" FPS")+L"   Q "+std::to_wstring(queued-waits)+L"   MAX "+value(capGap,L"/")+value(outGap,L" ms")+L"   CPU "+value(sensors.cpu,L"%")+
            L"    GPU "+value(sensors.gpu,L"%")+L"    "+value(sensors.watts,L" W")+L"    "+value(sensors.temperature,L" °C")+L"    VRAM "+value(sensors.vram,L" MiB");
        draw(line.c_str());
        if(!hidden)SetWindowPos(window,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_SHOWWINDOW);
        since=now;count=frames;captured=arrivals;waits=queued;
    }
};
