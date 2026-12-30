#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_3.h>
#include <roapi.h>
#include <winstring.h>
#include <memory>
#include <chrono>
#include <atomic>
#include <vector>
#include <cstdio>
#ifdef __MINGW32__
// MinGW defines boolean and BYTE as the same type.
#define ____FIReference_1_boolean_INTERFACE_DEFINED__
#endif
#include <windows.graphics.capture.h>
#include <windows.graphics.capture.interop.h>
#include <wrl/client.h>
#include <algorithm>
#include <iterator>
#include <string>
#include "live_vs.h"
#include "live_ps.h"
#include "live_sharp.h"
#include "live_detail.h"
#include "live_boost.h"
#include "live_adaptive.h"
#include "live_fine.h"
#include "texture.h"
#include "tiles.h"
#include "edge.h"
#include "packed.h"
static bool testOldEdge=false;
// Only called after the existing exact-scale and 24-pixel tile checks.
static constexpr bool wholePackedGroups(int width,int height){
    return width>0 && height>0 && width%8==0 && height%16==0;
}
static_assert(wholePackedGroups(3840,2160));
static_assert(!wholePackedGroups(3840,2136));
static_assert(!wholePackedGroups(3839,2160));
#include "reference.h"
static int testPath=0;
#include "live_history.h"
#include "live_bounds.h"
#include "live_resolve.h"
#include "live_present.h"
#include "hud.hpp"
#include <dwmapi.h>
using Microsoft::WRL::ComPtr;
using namespace ABI::Windows::Graphics;
using namespace ABI::Windows::Graphics::Capture;
namespace D=ABI::Windows::Graphics::DirectX::Direct3D11;
extern "C" HRESULT WINAPI CreateDirect3D11DeviceFromDXGIDevice(IDXGIDevice*,IInspectable**);
// MinGW lacks Windows SDK 26100 IGraphicsCaptureSession5.
struct CaptureInterval : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_MinUpdateInterval(ABI::Windows::Foundation::TimeSpan*)=0;
    virtual HRESULT STDMETHODCALLTYPE put_MinUpdateInterval(ABI::Windows::Foundation::TimeSpan)=0;
};
constexpr GUID intervalId={0x67c0ea62,0x1f85,0x5061,{0x92,0x5a,0x23,0x9b,0xe0,0xac,0x09,0xcb}};
struct Access : IUnknown { virtual HRESULT STDMETHODCALLTYPE GetInterface(REFIID,void**)=0; };
constexpr GUID accessId={0xa9b3d012,0x3df2,0x4ee3,{0xb8,0xd1,0x86,0x95,0xf4,0x57,0xd3,0xc1}};
void check(HRESULT hr){if(FAILED(hr)) throw hr;}
template<class T> ComPtr<T> factory(const wchar_t* name){
    HSTRING s{};
    check(WindowsCreateString(name,lstrlenW(name),&s));
    ComPtr<T> result;
    HRESULT hr=RoGetActivationFactory(s,IID_PPV_ARGS(&result));
    WindowsDeleteString(s);
    check(hr);
    return result;
}
template<class T> void closeObject(ComPtr<T>& obj){
    ComPtr<ABI::Windows::Foundation::IClosable> c;
    if(obj && SUCCEEDED(obj.As(&c))) c->Close();
    obj.Reset();
}
LRESULT CALLBACK overlayProc(HWND h,UINT msg,WPARAM wp,LPARAM lp){
    switch(msg){
    case WM_CREATE:SetWindowLongPtr(h,GWLP_USERDATA,LONG_PTR(reinterpret_cast<CREATESTRUCT*>(lp)->lpCreateParams));return 0;
    case WM_ERASEBKGND:return 1;
    case WM_MOUSEACTIVATE:return MA_NOACTIVATE;
    case WM_NCHITTEST:return HTTRANSPARENT;
    case WM_PAINT:{PAINTSTRUCT ps{};HDC dc=BeginPaint(h,&ps);
        EndPaint(h,&ps);return 0;}
    }
    return DefWindowProc(h,msg,wp,lp);
}
enum class Filter { Adaptive, Preview, Fast, Cubic, Boost, Fine, History, Light };
POINT mapHotspot(POINT pt,RECT src,RECT dst){
    auto axis=[](LONG x,LONG a,LONG b,LONG c,LONG d){
        return c+MulDiv(x-a,d-c-1,b-a-1);
    };
    return {axis(pt.x,src.left,src.right,dst.left,dst.right),
            axis(pt.y,src.top,src.bottom,dst.top,dst.bottom)};
}
using ArrivalHandler=ABI::Windows::Foundation::ITypedEventHandler<Direct3D11CaptureFramePool*,IInspectable*>;
// The callback owns its signal, never a reference to the UI or D3D context.
struct Arrival final:ArrivalHandler {
    LONG refs=1;
    std::atomic<int> signals{0};
    std::atomic<LONGLONG> maxGap{0};
    std::atomic<LONGLONG> notified{0};
    HANDLE ready=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    ~Arrival(){if(ready)CloseHandle(ready);}
    ULONG STDMETHODCALLTYPE AddRef() override{return InterlockedIncrement(&refs);}
    ULONG STDMETHODCALLTYPE Release() override{
        LONG left=InterlockedDecrement(&refs);
        if(!left)delete this;
        return left;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override{
        *out=nullptr;
        if(id!=__uuidof(IUnknown) && id!=__uuidof(ArrivalHandler) && id!=__uuidof(IAgileObject))return E_NOINTERFACE;
        *out=static_cast<ArrivalHandler*>(this);AddRef();return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Invoke(IDirect3D11CaptureFramePool*,IInspectable*) override{
        LARGE_INTEGER t{};QueryPerformanceCounter(&t);
        auto old=notified.exchange(t.QuadPart);
        auto gap=t.QuadPart-old;
        auto peak=maxGap.load();
        while(old && gap>peak && !maxGap.compare_exchange_weak(peak,gap)){}
        signals.fetch_add(1,std::memory_order_relaxed);
        SetEvent(ready);return S_OK;
    }
};
struct FrameStats {
    LONGLONG capture=0,submit=0,wait=0;
    unsigned busy=0,occluded=0,slow=0,count=0;
    unsigned lateNotice=0,lateSlot=0,pauses=0,merged=0;
    void record(LONGLONG gap,LONGLONG freq,LONGLONG notice=0,LONGLONG waitSpan=0){
        // Categories use a common QPC timeline. Leave mixed cases unassigned.
        if(gap>=freq)++pauses;
        else if(gap*50>freq){
            if(notice*5>=gap*4)++lateNotice;
            else if(waitSpan*5>=gap*4)++lateSlot;
        }
        ++count;
        if(gap*50>freq)++slow;
    }
    void merge(const FrameStats& part){
        capture=std::max(capture,part.capture);
        submit=std::max(submit,part.submit);
        wait=std::max(wait,part.wait);
        lateNotice+=part.lateNotice;lateSlot+=part.lateSlot;
        pauses+=part.pauses;merged+=part.merged;
        slow+=part.slow;count+=part.count;
        busy+=part.busy;
        occluded+=part.occluded;
    }
    void describe(wchar_t (&line)[160])const{
        LARGE_INTEGER freq{};QueryPerformanceFrequency(&freq);
        double ms=1000.0/freq.QuadPart;
        swprintf(line,160,L"峰值  通知 %.1f ms   提交 %.1f ms   等槽 %.1f ms\n提交间隔 >20 ms  %u/%u    忙 %u    遮挡 %u",
                 capture*ms,submit*ms,wait*ms,slow,count,busy,occluded);
    }
};
struct Live {
    FrameStats stats;
    LARGE_INTEGER waitStart{};
    LONGLONG intervalWait=0;
    int previousSignals=0;
    bool interrupted=false;
    FrameStats snapshot()const{
        auto result=stats;
        if(arrival)result.capture=std::max(result.capture,arrival->maxGap.load());
        result.submit=std::max(result.submit,maxSubmitGap);
        return result;
    }
    ComPtr<Arrival> arrival;
    EventRegistrationToken token{};
    bool empty=false;
    ComPtr<ID3D11Query> done;
    bool pendingDraw=false;
    struct InputView {
        ID3D11Texture2D* key=nullptr; // Kept alive by the view.
        ComPtr<ID3D11ShaderResourceView> view;
    } inputs[2];
    int created=0;
    ID3D11ShaderResourceView* inputView(ID3D11Texture2D* tex){
        for(auto& entry:inputs)if(entry.key==tex)return entry.view.Get();
        auto& entry=inputs[created++%2];
        check(device->CreateShaderResourceView(tex,nullptr,entry.view.ReleaseAndGetAddressOf()));
        entry.key=tex;
        return entry.view.Get();
    }
    HWND marker{};
    HANDLE slot{};
    bool waitingSlot=false,hasSlot=false;
    int slotWaits=0;
    bool canPull(){
        if(!slot || hasSlot)return true;
        DWORD state=WaitForSingleObject(slot,0);
        if(state==WAIT_FAILED)throw HRESULT_FROM_WIN32(GetLastError());
        if(state==WAIT_TIMEOUT){
            if(!waitingSlot){++slotWaits;QueryPerformanceCounter(&waitStart);}
            waitingSlot=true;
            return false;
        }
        hasSlot=true;waitingSlot=false;
        return true;
    }
    struct CursorScope {
        HMODULE dll=LoadLibraryExW(L"Magnification.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        using Init=BOOL(WINAPI*)();
        using Show=BOOL(WINAPI*)(BOOL);
        Init init=dll?Init(GetProcAddress(dll,"MagInitialize")):nullptr;
        Init done=dll?Init(GetProcAddress(dll,"MagUninitialize")):nullptr;
        Show show=dll?Show(GetProcAddress(dll,"MagShowSystemCursor")):nullptr;
        bool ready=false,hidden=false;
        void hide(){
            if(!ready && init && done && show)ready=init();
            if(ready && !hidden)hidden=show(FALSE);
        }
        void restore(){if(hidden && show(TRUE))hidden=false;}
        ~CursorScope(){restore();if(ready)done();if(dll)FreeLibrary(dll);}
    } systemCursor;
    // Recover premultiplied alpha from two composites without a colour key fringe.
    static bool paintCursor(HWND window,HCURSOR cursor,int w,int h){
        BITMAPINFO info{};
        info.bmiHeader={sizeof(BITMAPINFOHEADER),w,-2*h,1,32,BI_RGB};
        HDC dc=CreateCompatibleDC(nullptr);
        DWORD* pixels=nullptr;
        auto bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,reinterpret_cast<void**>(&pixels),nullptr,0);
        if(!bitmap){DeleteDC(dc);return false;}
        auto old=SelectObject(dc,bitmap);
        int count=w*h;
        std::fill_n(pixels,count,0xff000000u);
        std::fill_n(pixels+count,count,0xffffffffu);
        bool ok=DrawIconEx(dc,0,0,cursor,w,h,0,nullptr,DI_NORMAL) &&
                DrawIconEx(dc,0,h,cursor,w,h,0,nullptr,DI_NORMAL);
        GdiFlush();
        for(int i=0;i<count;i++){
            int alpha=255-std::max(0,int(pixels[i+count]&255)-int(pixels[i]&255));
            pixels[i]=(pixels[i]&0xffffff)|(DWORD(alpha)<<24);
        }
        POINT zero{};SIZE size{w,h};
        BLENDFUNCTION blend{AC_SRC_OVER,0,255,AC_SRC_ALPHA};
        ok=ok && UpdateLayeredWindow(window,nullptr,nullptr,&size,dc,&zero,0,&blend,ULW_ALPHA);
        SelectObject(dc,old);DeleteObject(bitmap);DeleteDC(dc);
        return ok;
    }
    POINT lastPoint{},hot{};
    HCURSOR shape{};
    void releaseMarker(){
        systemCursor.restore();
        if(marker && IsWindowVisible(marker))ShowWindow(marker,SW_HIDE);
    }
    void updateMarker(){
        CURSORINFO mouse{sizeof(mouse)};
        if(GetForegroundWindow()!=game || !GetCursorInfo(&mouse) || !mouse.hCursor ||
           !(mouse.flags&CURSOR_SHOWING))return releaseMarker();
        RECT src{},dst{};
        GetClientRect(game,&src);
        MapWindowPoints(game,nullptr,reinterpret_cast<POINT*>(&src),2);
        GetWindowRect(overlay,&dst);
        if(!PtInRect(&src,mouse.ptScreenPos) || EqualRect(&src,&dst) ||
           src.right-src.left<2 || src.bottom-src.top<2)return releaseMarker();
        POINT pt=mapHotspot(mouse.ptScreenPos,src,dst);
        if(shape!=mouse.hCursor){
            ICONINFO icon{};
            if(!GetIconInfo(mouse.hCursor,&icon))return releaseMarker();
            BITMAP bm{};
            GetObject(icon.hbmMask,sizeof(bm),&bm);
            DeleteObject(icon.hbmMask);
            if(!icon.hbmColor)bm.bmHeight/=2;
            else DeleteObject(icon.hbmColor);
            if(!bm.bmWidth || !bm.bmHeight)return releaseMarker();
            hot={LONG(icon.xHotspot),LONG(icon.yHotspot)};
            if(!marker){
                marker=CreateWindowEx(WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW|WS_EX_TOPMOST,
                    L"LumaSurface",L"",WS_POPUP,0,0,bm.bmWidth,bm.bmHeight,overlay,nullptr,GetModuleHandle(nullptr),mouse.hCursor);
                if(!marker)return releaseMarker();
            }
            if(!paintCursor(marker,mouse.hCursor,bm.bmWidth,bm.bmHeight))return releaseMarker();
            shape=mouse.hCursor;
        }else if(IsWindowVisible(marker) && pt.x==lastPoint.x && pt.y==lastPoint.y)return;
        lastPoint=pt;
        if(SetWindowPos(marker,HWND_TOPMOST,pt.x-hot.x,pt.y-hot.y,0,0,SWP_NOSIZE|SWP_NOACTIVATE|SWP_SHOWWINDOW)
           && GetForegroundWindow()==game)systemCursor.hide();
    }
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGISwapChain> chain;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps,temporal,blit;
    ComPtr<ID3D11ComputeShader> resolve;
    ComPtr<ID3D11RenderTargetView> mrt[3];
    ComPtr<ID3D11ShaderResourceView> planes[4];
    ComPtr<ID3D11UnorderedAccessView> resolved;
    ComPtr<ID3D11Texture2D> history,output;
    ComPtr<ID3D11ShaderResourceView> historyView;
    ULONGLONG historyAt=0;
    LONGLONG lastSubmit=0,maxSubmitGap=0;
    void showStats(ULONGLONG now){
        int capGap=-1,outGap=0;
        if(!hud || now-hud->since>=1000){
            LARGE_INTEGER freq{};QueryPerformanceFrequency(&freq);
            auto ms=[&](LONGLONG ticks){return int((ticks*1000+freq.QuadPart/2)/freq.QuadPart);};
            if(arrival){
                auto gap=arrival->maxGap.exchange(0);
                stats.capture=std::max(stats.capture,gap);
                capGap=ms(gap);
            }
            stats.submit=std::max(stats.submit,maxSubmitGap);
            outGap=ms(maxSubmitGap);maxSubmitGap=0;
        }
        if(!hud)hud=std::make_unique<Hud>();
        hud->path=activePath==2?L"EDGE":activePath==1?L"BASE":activePath==0?L"FAST":L"STD";
        hud->show(display,frames,now,false,arrival?arrival->signals.load():-1,slotWaits,capGap,outGap,overlay);
    }
    int reused=0;
    ComPtr<IDirect3D11CaptureFramePool> pool;
    ComPtr<IGraphicsCaptureSession> session;
    ComPtr<IGraphicsCaptureItem> item;
    SizeInt32 size{},content{};
    ComPtr<ID3D11Buffer> region;
    // The WGC texture includes visible decorations. Map the client rect to its pixel origin.
    RECT clientRegion() const {
        RECT client{},frame{};
        RECT all{0,0,size.Width,size.Height};
        if(!GetClientRect(game,&client))return all;
        MapWindowPoints(game,nullptr,reinterpret_cast<POINT*>(&client),2);
        if(FAILED(DwmGetWindowAttribute(game,DWMWA_EXTENDED_FRAME_BOUNDS,&frame,sizeof(frame))) ||
           frame.right-frame.left!=size.Width || frame.bottom-frame.top!=size.Height){
            if(!GetWindowRect(game,&frame) || frame.right-frame.left!=size.Width ||
               frame.bottom-frame.top!=size.Height)return all;
        }
        OffsetRect(&client,-frame.left,-frame.top);
        RECT result{};
        return IntersectRect(&result,&client,&all)?result:all;
    }
    HWND overlay{},game{};
    HMONITOR monitor{};
    RECT display{};
    bool displayChanged() const {
        MONITORINFO info{sizeof(info)};
        return MonitorFromWindow(game,MONITOR_DEFAULTTONEAREST)!=monitor ||
            !GetMonitorInfo(monitor,&info) || !EqualRect(&display,&info.rcMonitor);
    }
    std::unique_ptr<Hud> hud;
    ULONGLONG mismatch=0;
    void retire(bool keepHud=false){
        releaseMarker();
        if(marker)DestroyWindow(marker);
        marker=nullptr;
        if(!keepHud)hud.reset();
        if(pool && arrival)pool->remove_FrameArrived(token);
        for(auto& entry:inputs)entry={};
        closeObject(session);closeObject(pool);
    }
    int frames=0,outputW=0,outputH=0;
    ~Live(){
        retire();
        if(slot)CloseHandle(slot);
        if(overlay) DestroyWindow(overlay);
    }
    bool light=false;
    ComPtr<ID3D11ComputeShader> tiles;
    // 0 = original fast tiles, 1 = frozen reference, 2 = directional residual
    int requestedPath=0,activePath=-1;
    bool packedEdge=false;
    ComPtr<ID3D11UnorderedAccessView> tileTarget;
    void start(HWND window,Filter filter,bool probe=false,bool legacy=false,bool unlimited=false){
        bool small=filter==Filter::Preview;
        game=window;
        auto interop=factory<IGraphicsCaptureItemInterop>(L"Windows.Graphics.Capture.GraphicsCaptureItem");

        check(interop->CreateForWindow(game,IID_PPV_ARGS(&item)));
        check(item->get_Size(&size));
        MONITORINFO info{sizeof(info)};
        monitor=MonitorFromWindow(game,MONITOR_DEFAULTTONEAREST);
        if(!GetMonitorInfo(monitor,&info))throw E_FAIL;
        display=info.rcMonitor;
        RECT r=info.rcMonitor;
        int w=r.right-r.left,h=r.bottom-r.top;
        if(size.Width<=0 || size.Height<=0)throw E_INVALIDARG;
        RECT crop=clientRegion();
        content={crop.right-crop.left,crop.bottom-crop.top};
        int constants[]{int(crop.left),int(crop.top),content.Width,content.Height};
        double scale=std::min(double(w)/content.Width,double(h)/content.Height)*(small?.32:1.);
        int ow=std::max(1,int(content.Width*scale+.5)),oh=std::max(1,int(content.Height*scale+.5));
        if(probe)ow=oh=64;
        outputW=ow;outputH=oh;
        overlay=CreateWindowEx(WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW|WS_EX_TOPMOST,
            L"LumaSurface",L"LumaLive",WS_POPUP,small?r.right-ow:r.left+(w-ow)/2,small?r.top:r.top+(h-oh)/2,
            ow,oh,nullptr,nullptr,GetModuleHandle(nullptr),nullptr);
        if(!overlay || !SetLayeredWindowAttributes(overlay,0,255,LWA_ALPHA))throw E_FAIL;
        DXGI_SWAP_CHAIN_DESC desc{};
        desc.BufferDesc.Width=ow;desc.BufferDesc.Height=oh;
        desc.BufferDesc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count=1;desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount=2;desc.OutputWindow=overlay;desc.Windowed=TRUE;
        desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;
        desc.Flags=DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
        bool tiled = !legacy && filter==Filter::Light && ow*2==content.Width*3 &&
                     oh*2==content.Height*3 && ow%24==0 && oh%24==0;
        if(tiled){
            desc.BufferDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
            desc.BufferUsage|=DXGI_USAGE_UNORDERED_ACCESS;
        }
        auto create=[&]{
            return D3D11CreateDeviceAndSwapChain(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                nullptr,0,D3D11_SDK_VERSION,&desc,&chain,&device,nullptr,&ctx);
        };
        HRESULT createdChain=legacy ? E_FAIL : create();
        if(tiled && FAILED(createdChain)){
            tiled=false;
            desc.BufferDesc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
            desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
            createdChain=create();
        }
        if(FAILED(createdChain)){
            desc.SwapEffect=DXGI_SWAP_EFFECT_DISCARD;
            desc.Flags=0;
            check(create());
        }else{
            ComPtr<IDXGISwapChain2> flip;
            check(chain.As(&flip));
            check(flip->SetMaximumFrameLatency(1));
            slot=flip->GetFrameLatencyWaitableObject();
        }
        D3D11_QUERY_DESC event{D3D11_QUERY_EVENT,0};
        if(!slot)check(device->CreateQuery(&event,&done));
        ComPtr<IDXGIDevice1> dx;
        check(device.As(&dx));if(!slot)check(dx->SetMaximumFrameLatency(1));
        ComPtr<IInspectable> wrap;check(CreateDirect3D11DeviceFromDXGIDevice(dx.Get(),&wrap));
        ComPtr<D::IDirect3DDevice> winDevice;check(wrap.As(&winDevice));
        auto statics=factory<IDirect3D11CaptureFramePoolStatics2>(L"Windows.Graphics.Capture.Direct3D11CaptureFramePool");
        check(statics->CreateFreeThreaded(winDevice.Get(),static_cast<DirectX::DirectXPixelFormat>(87),2,size,&pool));
        check(pool->CreateCaptureSession(item.Get(),&session));
        if(unlimited){
            ComPtr<CaptureInterval> interval;
            if(SUCCEEDED(session->QueryInterface(intervalId,(void**)interval.GetAddressOf()))){
                ABI::Windows::Foundation::TimeSpan value{};
                interval->get_MinUpdateInterval(&value);
                auto before=value.Duration;
                auto result=interval->put_MinUpdateInterval({0});
                interval->get_MinUpdateInterval(&value);
                printf("interval_100ns=%lld -> %lld hr=%08lx\n",before,value.Duration,result);
            }
        }
        ComPtr<IGraphicsCaptureSession2> cursor;
        if(SUCCEEDED(session.As(&cursor)))cursor->put_IsCursorCaptureEnabled(false);
        ComPtr<ID3D11Texture2D> back;
        check(chain->GetBuffer(0,IID_PPV_ARGS(&back)));
        check(device->CreateRenderTargetView(back.Get(),nullptr,&target));
        check(device->CreateVertexShader(byte_vs,sizeof(byte_vs),nullptr,&vs));
        D3D11_BUFFER_DESC cb{};
        cb.ByteWidth=sizeof(constants);cb.Usage=D3D11_USAGE_IMMUTABLE;cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        D3D11_SUBRESOURCE_DATA initial{constants,0,0};
        check(device->CreateBuffer(&cb,&initial,&region));
        ctx->PSSetConstantBuffers(0,1,region.GetAddressOf());
        if(tiled && SUCCEEDED(device->CreateUnorderedAccessView(back.Get(),nullptr,&tileTarget))){
            if(requestedPath==2){
                if(!testOldEdge && wholePackedGroups(ow,oh) &&
                   SUCCEEDED(device->CreateComputeShader(packed_code,sizeof(packed_code),nullptr,&tiles))){
                    packedEdge=true;
                    activePath=2;
                }else if(SUCCEEDED(device->CreateComputeShader(edge_code,sizeof(edge_code),nullptr,&tiles))){
                    activePath=2;
                }
            }
            if(!tiles && requestedPath && SUCCEEDED(device->CreateComputeShader(reference_code,sizeof(reference_code),nullptr,&tiles)))activePath=1;
            if(!tiles && SUCCEEDED(device->CreateComputeShader(tile_code,sizeof(tile_code),nullptr,&tiles)))activePath=0;
        }
        printf("tile dispatch %d\n",int(tiles!=nullptr));
        if(ow==content.Width && oh==content.Height)
            check(device->CreatePixelShader(byte_sharp,sizeof(byte_sharp),nullptr,&ps));
        else if((filter==Filter::History || filter==Filter::Fine || filter==Filter::Light) && ow>content.Width){
            light=filter==Filter::Light && ow*2==content.Width*3 && oh*2==content.Height*3;
            if(light)check(device->CreatePixelShader(byte_light,sizeof(byte_light),nullptr,&ps));
            else check(device->CreatePixelShader(byte_fine,sizeof(byte_fine),nullptr,&ps));
            if(filter==Filter::History){
                output=back;
                D3D11_TEXTURE2D_DESC d{};back->GetDesc(&d);
                d.BindFlags=D3D11_BIND_SHADER_RESOURCE;d.MiscFlags=0;
                check(device->CreateTexture2D(&d,nullptr,&history));
                check(device->CreateShaderResourceView(history.Get(),nullptr,&historyView));
                check(device->CreatePixelShader(byte_bounds,sizeof(byte_bounds),nullptr,&temporal));
                check(device->CreatePixelShader(byte_present,sizeof(byte_present),nullptr,&blit));
                check(device->CreateComputeShader(byte_resolve,sizeof(byte_resolve),nullptr,&resolve));
                for(int i=0;i<4;i++){
                    d.Format=i==3?DXGI_FORMAT_R8G8B8A8_UNORM:DXGI_FORMAT_R16G16B16A16_FLOAT;
                    d.BindFlags=D3D11_BIND_SHADER_RESOURCE|(i==3?D3D11_BIND_UNORDERED_ACCESS:D3D11_BIND_RENDER_TARGET);
                    ComPtr<ID3D11Texture2D> tex;
                    check(device->CreateTexture2D(&d,nullptr,&tex));
                    check(device->CreateShaderResourceView(tex.Get(),nullptr,&planes[i]));
                    if(i==3)check(device->CreateUnorderedAccessView(tex.Get(),nullptr,&resolved));
                    else check(device->CreateRenderTargetView(tex.Get(),nullptr,&mrt[i]));
                }
            }
        }
        else if(filter==Filter::Adaptive && ow>content.Width)
            check(device->CreatePixelShader(byte_adaptive,sizeof(byte_adaptive),nullptr,&ps));
        else if(filter==Filter::Boost && ow>content.Width)
            check(device->CreatePixelShader(byte_boost,sizeof(byte_boost),nullptr,&ps));
        else if(filter==Filter::Cubic && ow>content.Width)
            check(device->CreatePixelShader(byte_detail,sizeof(byte_detail),nullptr,&ps));
        else check(device->CreatePixelShader(byte_ps,sizeof(byte_ps),nullptr,&ps));
        printf("diag capture=%dx%d output=%dx%d scale=%.4f light=%d filter=%d sharp_branch=%d\n",content.Width,content.Height,ow,oh,double(ow)/content.Width,light?1:0,int(filter),(ow==content.Width&&oh==content.Height)?1:0);
        D3D11_VIEWPORT vp{0,0,float(ow),float(oh),0,1};
        ctx->RSSetViewports(1,&vp);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vs.Get(),nullptr,0);ctx->PSSetShader(ps.Get(),nullptr,0);
        ComPtr<Arrival> handler;
        handler.Attach(new Arrival);
        if(handler->ready && SUCCEEDED(pool->add_FrameArrived(handler.Get(),&token)))arrival=handler;
        check(session->StartCapture());
    }
    int samples=0,first=-1,last=-1;
    double total=0;
    bool tick(bool test=false,double* age=nullptr,bool hidden=false){
        empty=false;
        if(!canPull())return true;
        if(waitStart.QuadPart){
            LARGE_INTEGER t{};QueryPerformanceCounter(&t);
            stats.wait=std::max(stats.wait,t.QuadPart-waitStart.QuadPart);
            intervalWait+=t.QuadPart-waitStart.QuadPart;
            waitStart.QuadPart=0;
        }
        if(arrival)ResetEvent(arrival->ready);
        int signals=arrival?arrival->signals.load():0;
        auto stamp=arrival?arrival->notified.load():0;
        ComPtr<IDirect3D11CaptureFrame> frame;
        check(pool->TryGetNextFrame(&frame));
        empty=!frame;
        if(empty)return true;
        ComPtr<IDirect3D11CaptureFrame> newer;
        check(pool->TryGetNextFrame(&newer));
        bool single=arrival && !interrupted && !newer && signals-previousSignals==1 &&
                    arrival->signals.load()==signals && arrival->notified.load()==stamp;
        if(newer){++stats.merged;closeObject(frame);frame=std::move(newer);}
        // A static source can send just one frame. Validate it like every other frame.
        if(age && stamp){
            LARGE_INTEGER q{},freq{};QueryPerformanceCounter(&q);QueryPerformanceFrequency(&freq);
            *age=(q.QuadPart-stamp)*1000.0/freq.QuadPart;
        }
        SizeInt32 s;check(frame->get_ContentSize(&s));
        if(s.Width<=0 || s.Height<=0){closeObject(frame);mismatch=0;return true;}
        if(s.Width!=size.Width || s.Height!=size.Height){
            closeObject(frame);
            auto now=GetTickCount64();
            if(!mismatch)mismatch=now;
            return now-mismatch<180;
        }
        mismatch=0;
        if(!slot && pendingDraw){
            HRESULT result=ctx->GetData(done.Get(),nullptr,0,D3D11_ASYNC_GETDATA_DONOTFLUSH);
            check(result);
            if(result==S_FALSE){closeObject(frame);return true;}
        }
        ComPtr<D::IDirect3DSurface> surface;
        check(frame->get_Surface(&surface));
        ComPtr<Access> access;check(surface->QueryInterface(accessId,(void**)&access));
        ComPtr<ID3D11Texture2D> tex;check(access->GetInterface(IID_PPV_ARGS(&tex)));
        auto view=inputView(tex.Get());
        ctx->OMSetRenderTargets(1,target.GetAddressOf(),nullptr);
        ctx->PSSetShaderResources(0,1,&view);
        ComPtr<ID3D11Query> freq,begin,end;
        if(test){
            D3D11_QUERY_DESC q{D3D11_QUERY_TIMESTAMP_DISJOINT,0};
            check(device->CreateQuery(&q,&freq));
            q.Query=D3D11_QUERY_TIMESTAMP;
            check(device->CreateQuery(&q,&begin));check(device->CreateQuery(&q,&end));
            ctx->Begin(freq.Get());ctx->End(begin.Get());
        }
        auto drawAt=GetTickCount64();
        if(temporal && historyAt && drawAt-historyAt<42){
            ID3D11RenderTargetView* targets[]={mrt[0].Get(),mrt[1].Get(),mrt[2].Get()};
            ctx->OMSetRenderTargets(3,targets,nullptr);
            ctx->PSSetShader(temporal.Get(),nullptr,0);
            ctx->Draw(3,0);
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
            ID3D11ShaderResourceView* inputs[]={planes[0].Get(),historyView.Get(),planes[1].Get(),planes[2].Get()};
            ctx->CSSetShader(resolve.Get(),nullptr,0);
            ctx->CSSetShaderResources(0,4,inputs);
            ctx->CSSetUnorderedAccessViews(0,1,resolved.GetAddressOf(),nullptr);
            ctx->Dispatch((outputW+15)/16,(outputH+7)/8,1);
            ID3D11ShaderResourceView* none[4]{};
            ID3D11UnorderedAccessView* nullView=nullptr;
            ctx->CSSetShaderResources(0,4,none);
            ctx->CSSetUnorderedAccessViews(0,1,&nullView,nullptr);
            ctx->OMSetRenderTargets(1,target.GetAddressOf(),nullptr);
            ctx->PSSetShader(blit.Get(),nullptr,0);
            ctx->PSSetShaderResources(0,1,planes[3].GetAddressOf());
            ++reused;
        }else if(temporal)ctx->PSSetShader(ps.Get(),nullptr,0);
        if(tiles){
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
            ctx->CSSetShader(tiles.Get(),nullptr,0);
            ctx->CSSetConstantBuffers(0,1,region.GetAddressOf());
            ctx->CSSetShaderResources(0,1,&view);
            ctx->CSSetUnorderedAccessViews(0,1,tileTarget.GetAddressOf(),nullptr);
            if(packedEdge)ctx->Dispatch(outputW/8,outputH/16,1);
            else if(activePath==2)ctx->Dispatch(outputW/4,outputH/8,1);
            else if(activePath==1)ctx->Dispatch(outputW/24,outputH/24,1);
            else ctx->Dispatch(outputW/12,outputH/24,1);
            ID3D11UnorderedAccessView* emptyTarget=nullptr;
            ID3D11ShaderResourceView* emptySource=nullptr;
            ctx->CSSetUnorderedAccessViews(0,1,&emptyTarget,nullptr);
            ctx->CSSetShaderResources(0,1,&emptySource);
        }else ctx->Draw(3,0);
        if(temporal){
            historyAt=drawAt;
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
            ctx->CopyResource(history.Get(),output.Get());
        }
        if(test){
            ctx->End(end.Get());ctx->End(freq.Get());
            ComPtr<ID3D11Texture2D> back,read;
            check(chain->GetBuffer(0,IID_PPV_ARGS(&back)));
            D3D11_TEXTURE2D_DESC d{};
            back->GetDesc(&d);
            UINT row=content.Height<size.Height?0:d.Height/2;
            D3D11_BOX box{d.Width/2,row,0,d.Width/2+1,row+1,1};
            d.Width=d.Height=1;
            d.BindFlags=d.MiscFlags=0;d.Usage=D3D11_USAGE_STAGING;
            d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            check(device->CreateTexture2D(&d,nullptr,&read));
            ctx->CopySubresourceRegion(read.Get(),0,0,0,0,back.Get(),0,&box);
            D3D11_MAPPED_SUBRESOURCE mapped{};
            check(ctx->Map(read.Get(),0,D3D11_MAP_READ,0,&mapped));
            auto rgb=static_cast<BYTE*>(mapped.pData);
            if(rgb[0]==(d.Format==DXGI_FORMAT_R8G8B8A8_UNORM?25:165) && rgb[2]==(d.Format==DXGI_FORMAT_R8G8B8A8_UNORM?165:25)){
                if(first<0)first=rgb[1];
                last=rgb[1];
            }
            ctx->Unmap(read.Get(),0);
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT timing{};
            UINT64 a{},b{};
            if(frames>=5 && ctx->GetData(freq.Get(),&timing,sizeof(timing),0)==S_OK && !timing.Disjoint &&
                ctx->GetData(begin.Get(),&a,sizeof(a),0)==S_OK && ctx->GetData(end.Get(),&b,sizeof(b),0)==S_OK){
                printf("draw %.7f\n",1000.0*(b-a)/timing.Frequency);total+=1000.0*(b-a)/timing.Frequency;
                samples++;
            }
        }
        ID3D11ShaderResourceView* blank=nullptr;
        ctx->PSSetShaderResources(0,1,&blank);
        closeObject(frame);
        if(!slot)ctx->End(done.Get());
        pendingDraw=true;
        hasSlot=false;
        HRESULT hr=chain->Present(0,DXGI_PRESENT_DO_NOT_WAIT);
        if(hr==DXGI_STATUS_OCCLUDED || hr==DXGI_ERROR_WAS_STILL_DRAWING){
            interrupted=true;
            if(hr==DXGI_STATUS_OCCLUDED)++stats.occluded;
            else ++stats.busy;
            ctx->Flush();return true;
        }
        check(hr);
        {
            LARGE_INTEGER t{};QueryPerformanceCounter(&t);
            if(lastSubmit){
                static const auto freq=[](){LARGE_INTEGER f{};QueryPerformanceFrequency(&f);return f.QuadPart;}();
                auto gap=t.QuadPart-lastSubmit;
                auto notice=single && stamp>lastSubmit ? stamp-lastSubmit : 0;
                stats.record(gap,freq,notice,intervalWait);
                maxSubmitGap=std::max(maxSubmitGap,gap);
            }
            lastSubmit=t.QuadPart;
            previousSignals=signals;
            interrupted=false;
            intervalWait=0;
        }
        if(!frames++ && !test && !hidden)ShowWindow(overlay,SW_SHOWNOACTIVATE);
        return true;
    }
};

int testLive(Filter filter,int width,bool move,bool framed,bool pacing,bool probe,bool legacy,bool uncapped,bool baseline,bool still){
    DWORD style=framed?WS_OVERLAPPEDWINDOW:WS_POPUP;
    RECT outer{0,0,width,width*9/16};
    AdjustWindowRectExForDpi(&outer,style,FALSE,WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,GetDpiForSystem());
    HWND src=CreateWindowEx(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"STATIC",L"Live test",
        style|WS_DISABLED,0,0,outer.right-outer.left,outer.bottom-outer.top,nullptr,nullptr,GetModuleHandle(nullptr),nullptr);
    SetWindowPos(src,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_SHOWWINDOW);
    auto paint=[&](int index){
        HDC dc=GetDC(src);
        RECT r{0,0,width,width*9/16};
        HBRUSH brush=CreateSolidBrush(RGB(25,75+index,165));
        FillRect(dc,&r,brush);DeleteObject(brush);ReleaseDC(src,dc);
        GdiFlush();
    };
    auto measure=[&](Live& live){
        auto start=GetTickCount64();
        while(GetTickCount64()-start<3500 && live.frames<60){
            MSG m;
            while(PeekMessage(&m,nullptr,0,0,PM_REMOVE)) DispatchMessage(&m);
            paint(live.frames);
            if(!live.tick(true))break;
            Sleep(8);
        }
        DWORD elapsed=DWORD(GetTickCount64()-start);
        printf("frames=%d elapsed_ms=%lu\n",live.frames,elapsed);
        RECT r{};GetWindowRect(live.overlay,&r);
        printf("output=%ldx%ld green=%d..%d samples=%d mean_draw_ms=%.5f\n",
            r.right-r.left,r.bottom-r.top,live.first,live.last,live.samples,live.total/std::max(1,live.samples));
        RECT visible{};
        return IntersectRect(&visible,&r,&live.display) && EqualRect(&visible,&r) &&
            live.frames>=10 && live.samples && live.first>=0 && live.last>live.first;
    };
    auto live=std::make_unique<Live>();
    if(still)UpdateWindow(src);
    paint(0);
    if(still)DwmFlush();
    live->requestedPath=testPath;
    live->start(src,filter,probe,legacy,uncapped && !baseline);
    printf("requested %d actual %d\n",testPath,live->activePath);
    printf("packed_edge %d\n",int(live->packedEdge));
    if(testPath && width==2560 && live->activePath!=testPath)return 31;
    if(width==2560 && live->packedEdge!=(testPath==2 && !testOldEdge))return 32;
    if(width==3840 && (live->packedEdge || live->activePath!=-1))return 33;
    if(still){
        // The input was painted exactly once. A static window need not signal again.
        const auto start=GetTickCount64();
        while(!live->frames && GetTickCount64()-start<2000){
            MSG m;
            while(PeekMessage(&m,nullptr,0,0,PM_REMOVE))DispatchMessage(&m);
            if(!live->tick(true,nullptr,true))break;
            if(!live->frames)Sleep(10);
        }
        const bool pass=live->frames>0 && live->first==75;
        printf("static frame=%d green=%d\n",live->frames,live->first);
        live.reset();DestroyWindow(src);
        return pass?0:34;
    }
    if(probe){
        RECT box{};GetWindowRect(live->overlay,&box);
        POINT pt{box.left+32,box.top+32};
        ShowWindow(live->overlay,SW_SHOWNOACTIVATE);
        for(int i=0;i<8;i++){
            float rgb[]{.2f,.4f,.6f,1};
            live->ctx->ClearRenderTargetView(live->target.Get(),rgb);
            check(live->chain->Present(0,0));
            DwmFlush();
        }
        HDC dc=GetDC(nullptr);
        auto pixel=GetPixel(dc,pt.x,pt.y);ReleaseDC(nullptr,dc);
        bool color=abs(GetRValue(pixel)-51)<6 && abs(GetGValue(pixel)-102)<6 && abs(GetBValue(pixel)-153)<6;
        bool through=WindowFromPoint(pt)!=live->overlay;
        printf("flip=%d color=%d passthrough=%d\n",int(live->slot!=nullptr),int(color),int(through));
        bool ok=live->slot && color && through;
        live.reset();DestroyWindow(src);
        return ok?0:10;
    }
    printf("capture=%dx%d content=%dx%d\n",live->size.Width,live->size.Height,live->content.Width,live->content.Height);
    if(framed && (live->content.Width!=width || live->content.Height!=width*9/16 ||
        live->size.Height<=live->content.Height))return 5;
    if(uncapped){
        if(!live->arrival || !live->slot)return 12;
        using namespace std::chrono;
        auto start=steady_clock::now(),next=start;
        HANDLE timer=CreateWaitableTimerExW(nullptr,nullptr,2,TIMER_ALL_ACCESS);
        int paints=0;
        std::vector<double> gaps,costs;
        auto last=start;
        while(steady_clock::now()-start<2s){
            MSG msg;
            while(PeekMessage(&msg,nullptr,0,0,PM_REMOVE))DispatchMessage(&msg);
            if(steady_clock::now()>=next){paint(++paints);next=steady_clock::now()+5ms;}
            LARGE_INTEGER due{};
            due.QuadPart=-std::max<long long>(1,duration_cast<nanoseconds>(next-steady_clock::now()).count()/100);
            SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE);
            bool busy=live->waitingSlot;
            HANDLE handles[]{timer,busy?live->slot:live->arrival->ready};
            DWORD result=WaitForMultipleObjects(2,handles,FALSE,32);
            if(result==WAIT_FAILED)return 13;
            if(result!=WAIT_OBJECT_0+1)continue;
            if(busy){live->hasSlot=true;live->waitingSlot=false;}
            auto t=steady_clock::now();
            int before=live->frames;
            if(!live->tick(false,nullptr,true))break;
            if(live->frames!=before){
                auto end=steady_clock::now();
                if(before>4){
                    gaps.push_back(duration<double,std::milli>(end-last).count());
                    costs.push_back(duration<double,std::milli>(end-t).count());
                }
                last=end;
            }
        }
        double duration=std::chrono::duration<double>(steady_clock::now()-start).count();
        CloseHandle(timer);
        printf("paints=%d notifications=%d submitted=%d seconds=%.4f fps=%.2f waits=%d\n",
            paints,live->arrival->signals.load(),live->frames,duration,live->frames/duration,live->slotWaits);
        auto stats=live->snapshot();
        if(!stats.capture || !stats.submit || stats.count+1!=unsigned(live->frames))return 21;
        printf("peak ticks capture=%lld submit=%lld wait=%lld busy=%u occluded=%u\n",
               stats.capture,stats.submit,stats.wait,stats.busy,stats.occluded);
        printf("slow %u notice %u slot %u pause %u merged %u\n",stats.slow,stats.lateNotice,
            stats.lateSlot,stats.pauses,stats.merged);
        if(!gaps.empty()){
            std::sort(gaps.begin(),gaps.end());std::sort(costs.begin(),costs.end());
            auto i=gaps.size()*99/100;
            printf("views=%d p99_gap_ms=%.3f p99_tick_ms=%.3f max_gap_ms=%.3f\n",live->created,gaps[i],costs[i],gaps.back());
        }
        bool ok=baseline?live->frames>0:live->frames>60*duration;
        live.reset();DestroyWindow(src);
        return ok?0:14;
    }
    if(pacing || legacy){
        printf("flip=%d\n",int(live->slot!=nullptr));
        if(!live->arrival)return 6;
        using namespace std::chrono;
        using Clock=steady_clock;
        HANDLE timer=CreateWaitableTimerExW(nullptr,nullptr,2,TIMER_ALL_ACCESS);
        bool pass=true;
        for(bool notify:{false,true,true,false}){
            auto start=Clock::now(),paintAt=start,next=start;
            int index=0,wakes=0,initialWaits=live->slotWaits;
            bool event=false;
            std::vector<double> ages;
            while(Clock::now()-start<1500ms){
                MSG msg;
                while(PeekMessage(&msg,nullptr,0,0,PM_REMOVE))DispatchMessage(&msg);
                auto now=Clock::now();
                if(now>=paintAt){paint(++index);paintAt+=23ms;}

                if(now>=next || event){
                    double age=-1;
                    auto before=live->frames;
                    if(!live->tick(true,&age))return 7;
                    if(now>=next)next+=16666667ns;
                    else if(!live->empty && !live->waitingSlot){next=std::max(next,now+12500001ns);wakes++;}
                    if(before!=live->frames && index>5 && age>=0)ages.push_back(age);
                }
                LARGE_INTEGER due{};
                due.QuadPart=-std::max<long long>(1,duration_cast<nanoseconds>(std::min(next,paintAt)-Clock::now()).count()/100);
                SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE);
                bool slotWait=live->waitingSlot;
                HANDLE handles[]{timer,slotWait?live->slot:live->arrival->ready};
                event=WaitForMultipleObjects(notify && (live->empty || slotWait)?2:1,handles,FALSE,200)==WAIT_OBJECT_0+1;
                if(event && slotWait){
                    live->hasSlot=true;
                    live->waitingSlot=false;
                }
            }
            printf("slot_waits=%d\n",live->slotWaits-initialWaits);
            if(ages.size()<20)return 8;
            std::sort(ages.begin(),ages.end());
            printf("notify=%d wakes=%d n=%zu median_notify_to_pull_ms=%.3f p95_notify_to_pull_ms=%.3f\n",int(notify),wakes,ages.size(),ages[ages.size()/2],ages[ages.size()*95/100]);
            pass=pass && (!notify || wakes>0) && ages.front()>=0;
        }
        CloseHandle(timer);live.reset();DestroyWindow(src);
        return pass?0:9;
    }
    bool ok=measure(*live);
    if(live->temporal){
        printf("history_draws=%d\n",live->reused);
        ok=ok && live->reused>0;
    }
    if(move){
        std::vector<HMONITOR> screens;
        EnumDisplayMonitors(nullptr,nullptr,[](HMONITOR m,HDC,LPRECT,LPARAM data)->BOOL{
            reinterpret_cast<std::vector<HMONITOR>*>(data)->push_back(m);return TRUE;
        },LPARAM(&screens));
        screens.push_back(live->monitor);
        for(auto m:screens){
            if(m==live->monitor)continue;
            MONITORINFO info{sizeof(info)};GetMonitorInfo(m,&info);
            SetWindowPos(src,HWND_BOTTOM,info.rcMonitor.left+10,info.rcMonitor.top+10,0,0,
                SWP_NOSIZE|SWP_NOACTIVATE);
            if(!live->displayChanged())return 3;
            live=std::make_unique<Live>();
            paint(0);
            live->start(src,filter);
            if(live->monitor!=m || !measure(*live))ok=false;
        }
    }
    live.reset();DestroyWindow(src);
    return ok?0:2;
}
#include "panel.hpp"
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR args,int){
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    bool framed=wcscmp(args,L"--test-borderless")==0;
    auto is=[&](const wchar_t* key){return wcscmp(args,key)==0;};
    if(is(L"--test-edge")||is(L"--test-edge-pacing")||is(L"--test-edge-4k"))testPath=2;
    if(is(L"--test-edge-old")){testOldEdge=true;testPath=2;}
    const bool still=is(L"--test-static");
    if(still)testPath=2;
    if(is(L"--test-base"))testPath=1;
    if(is(L"--test-edge-pacing"))args=const_cast<wchar_t*>(L"--test-light-pacing");
    if(is(L"--test-edge-4k"))args=const_cast<wchar_t*>(L"--test-light-4k");
    Filter filter=(testPath || is(L"--test-light-pacing") || is(L"--test-light") || is(L"--test-light-4k"))?Filter::Light:is(L"--test-fast")?Filter::Fast:is(L"--test-classic")?Filter::Cubic:
        is(L"--test-boost")?Filter::Boost:(is(L"--test-fine") || is(L"--test-fine-4k") || is(L"--test-default-interval") || is(L"--test-uncapped") || is(L"--test-blt") || is(L"--test-pacing"))?Filter::Fine:(is(L"--test-history") || is(L"--test-history-fast"))?Filter::History:is(L"--test")?Filter::Preview:Filter::Adaptive;
    // diagnostic-only addition: --test-light-4k / --test-fine-4k let the Light/Fine
    // paths be exercised at native 3840x2160; no existing flag's behavior changes.
    if(is(L"--test-stats")){
        FrameStats x,y;
        x.record(20,1000,20);x.record(25,1000,20);x.record(1000,1000,980);
        y.record(25,1000,2,21);y.record(25,1000,12,12);y.merged=3;x.merge(y);
        if(x.count!=5 || x.slow!=4 || x.pauses!=1 || x.lateNotice!=1 ||
           x.lateSlot!=1 || x.merged!=3)return 22;
        FrameStats total{45,22,11,2,0};
        total.record(20,1000);total.record(21,1000);total.merge({12,44,6,1,3,1,2});
        wchar_t info[160]{};total.describe(info);
        return total.count==4 && total.slow==2 && total.capture==45 && total.submit==44 && total.wait==11 &&
               total.busy==3 && total.occluded==3 && wcschr(info,L'\n') ? 0:19;
    }
    bool move=is(L"--test-move");
    int width=(is(L"--test-4k") || is(L"--test-light-4k") || is(L"--test-fine-4k"))?3840:move || is(L"--test-full") || is(L"--test")?320:2560;
    bool test=is(L"--test-flip") || framed || move || filter!=Filter::Adaptive || is(L"--test-full") || is(L"--test-2k") || is(L"--test-4k");
    try {
        check(RoInitialize(RO_INIT_MULTITHREADED));
        WNDCLASS overlayClass{};
        overlayClass.lpfnWndProc=overlayProc;overlayClass.hInstance=GetModuleHandle(nullptr);
        overlayClass.lpszClassName=L"LumaSurface";
        if(!RegisterClass(&overlayClass))throw HRESULT_FROM_WIN32(GetLastError());
        if(wcscmp(args,L"--test-cursor")==0){
            HWND testWindow=CreateWindowEx(WS_EX_LAYERED|WS_EX_TOOLWINDOW,L"LumaSurface",L"",WS_POPUP,
                0,0,32,32,nullptr,nullptr,GetModuleHandle(nullptr),nullptr);
            bool ok=testWindow && Live::paintCursor(testWindow,LoadCursor(nullptr,IDC_ARROW),32,32)
                               && Live::paintCursor(testWindow,LoadCursor(nullptr,IDC_HAND),48,48);
            if(testWindow)DestroyWindow(testWindow);
            return ok?0:14;
        }
        if(wcscmp(args,L"--test-slot")==0){
            Live live;
            live.slot=CreateEvent(nullptr,FALSE,FALSE,nullptr);
            bool ok=!live.canPull() && !live.canPull() && live.slotWaits==1 && live.waitingSlot;
            SetEvent(live.slot);
            ok=ok && live.canPull() && live.canPull() && !live.waitingSlot;
            live.hasSlot=false;
            ok=ok && !live.canPull() && live.slotWaits==2;
            printf("slot_retention=%d waits=%d\n",int(ok),live.slotWaits);
            return ok?0:11;
        }
        if(wcscmp(args,L"--test-hud")==0){
            HWND parent=CreateWindowEx(WS_EX_TOOLWINDOW,L"LumaSurface",L"",WS_POPUP,0,0,10,10,nullptr,nullptr,GetModuleHandle(nullptr),nullptr);
            Hud hud;
            RECT area{0,0,2560,1440};
            hud.show(area,10,1000,true,10,0,-1,0,parent);
            if(!parent || GetWindow(hud.window,GW_OWNER)!=parent)return 12;
            Sleep(1400);
            hud.show(area,70,2000,false,110,2,17,29,parent);
            if(!IsWindowVisible(hud.window))return 13;
            ShowWindow(hud.window,SW_HIDE);
            wchar_t label[200]{};GetWindowText(hud.window,label,200);
            RECT bounds{};GetWindowRect(hud.window,&bounds);
            printf("fps60=%d cpu=%d gpu=%d watts=%d temperature=%d vramMiB=%d right=%ld top=%ld\n",
                wcsstr(label,L"60 FPS")!=nullptr,hud.sensors.cpu.load(),hud.sensors.gpu.load(),
                hud.sensors.watts.load(),hud.sensors.temperature.load(),hud.sensors.vram.load(),bounds.right,bounds.top);
            printf("transparent=%d ink=%d\n",hud.transparent,hud.ink);
            return hud.transparent>0 && hud.ink>0 && wcsstr(label,L"60 FPS") && wcsstr(label,L"CAP 100") && wcsstr(label,L"Q 2") && wcsstr(label,L"17/29 ms") && hud.sensors.cpu>=0 && bounds.right==2548 && bounds.top==12?0:6;
        }
        int code=test?testLive(filter,width,move,framed,is(L"--test-pacing"),is(L"--test-flip"),is(L"--test-blt"),is(L"--test-light-pacing") || is(L"--test-history-fast") || is(L"--test-uncapped") || is(L"--test-default-interval"),is(L"--test-default-interval"),still):run(wcscmp(args,L"--test-ui")==0);
        RoUninitialize();
        return code;
    }catch(HRESULT hr){
        wchar_t text[200];
        swprintf(text,200,L"启动或捕获失败 0x%08lX。请检查快捷键是否被占用，并尝试无边框全屏。",hr);
        if(!test)MessageBox(nullptr,text,L"织光 Live",MB_ICONWARNING);
        printf("HRESULT %08lx\n",hr);
        return 1;
    }
}
