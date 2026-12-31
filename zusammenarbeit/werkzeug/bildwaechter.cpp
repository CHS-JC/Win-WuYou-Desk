// x64 Native Tools: cl /nologo /std:c++20 /EHsc /O2 /W4 /WX bildwaechter.cpp
// bildwaechter --verify | --test out.csv | out.csv seconds left top width height
// Primary monitor, physical pixels. Exit 3 on user input, no partial CSV.
// Each GPU group reduces a tile to one RGB mean. Only scalar statistics leave RAM.
#define NOMINMAX
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <d3dcompiler.h>
#include <dwmapi.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <stdexcept>
#include <string>
#include <vector>
#pragma comment(lib,"d3d11.lib")
#pragma comment(lib,"dxgi.lib")
#pragma comment(lib,"d3dcompiler.lib")
#pragma comment(lib,"user32.lib")
#pragma comment(lib,"gdi32.lib")
#pragma comment(lib,"dwmapi.lib")
using Microsoft::WRL::ComPtr;
using Tick = long long;
Tick qpc() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }
const Tick hz = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f.QuadPart; }();
double ms(Tick t) { return 1000. * double(t) / double(hz); }
void check(HRESULT hr) {
    if (FAILED(hr)) {
        char buf[64]; sprintf_s(buf, "HRESULT 0x%08lx", static_cast<unsigned long>(hr));
        throw std::runtime_error(buf);
    }
}
DWORD inputTime() {
    LASTINPUTINFO li{sizeof(li), 0};
    if (!GetLastInputInfo(&li)) throw std::runtime_error("GetLastInputInfo failed");
    return li.dwTime;
}

constexpr int tiles = 80 * 45;
using Grid = std::array<unsigned, tiles>;
struct Sample { Grid all, roi; };
struct Row {
    Tick t;
    unsigned accumulated;
    double full, delta, light;
    double flash = 0, stall = 0;
    bool jump = false;
};
double distance(const Grid& a, const Grid& b) {
    unsigned sum = 0;
    for (int i = 0; i < tiles; ++i)
        for (int k : {0, 8, 16})
            sum += unsigned(abs(int((a[i] >> k) & 255) - int((b[i] >> k) & 255)));
    return sum / (3. * tiles);
}
double brightness(const Grid& a) {
    unsigned sum = 0;
    for (auto v : a) sum += 54*(v&255) + 183*((v>>8)&255) + 19*((v>>16)&255);
    return sum / (256. * tiles);
}
struct Series {
    std::vector<Row> rows;
    std::deque<Grid> recent;
    Grid lastFull{};
    // 0..255 mean absolute RGB error. Candidates, not attribution to an app.
    static constexpr double moving = .35, flashMin = 6;
    size_t nextFlash = 1;
    void add(Tick t, unsigned count, const Sample& s) {
        if (!rows.empty() && t <= rows.back().t) return;
        const size_t n = rows.size();
        rows.push_back({t, count, n ? distance(lastFull,s.all) : 0,
                        n ? distance(recent.back(),s.roi) : 0, brightness(s.roi)});
        lastFull = s.all;
        recent.push_back(s.roi);
        // Keep one reference preceding the 80 ms window.
        while (recent.size() > 2 && ms(t - rows[n+2-recent.size()].t) > 80) recent.pop_front();
        if (rows[n].delta < flashMin) return;
        for (size_t j = std::max(nextFlash,n+2-recent.size()); j < n; ++j) {
            if (rows[j].delta < flashMin || ms(t-rows[j].t)>80) continue;
            const auto& before = recent[j+recent.size()-n-2];
            const double back = distance(before,s.roi);
            if (back > std::min(rows[j].delta,rows[n].delta)*.3) continue;
            bool away = true;
            for (size_t k=j; k<n; ++k) {
                const auto& middle = recent[k+recent.size()-n-1];
                if (std::min(distance(before,middle),distance(s.roi,middle)) < flashMin) { away=false; break; }
            }
            if (away) {
                rows[j].flash = ms(t-rows[j].t);
                nextFlash = n+1;
                break;
            }
        }
    }
    void finish() {
        size_t prev = 0;
        for (size_t i=1; i<rows.size(); ++i) {
            Row& r = rows[i];
            if (r.delta >= moving) {
                if (prev && ms(r.t-rows[prev].t) >= 25) r.stall = ms(r.t-rows[prev].t);
                prev = i;
                if (i>1 && i+1<rows.size())
                    r.jump = r.delta > 2*(rows[i-1].delta + rows[i+1].delta);
            }
        }
    }
    std::array<int,3> counts() const {
        std::array<int,3> n{};
        for (const auto& r : rows) { n[0]+=r.flash>0; n[1]+=r.stall>0; n[2]+=r.jump; }
        return n;
    }
};
void verify() {
    for (int mode : {0,1,2,3,4}) {
        Series seq;
        Sample s{};
        for (int i=0;i<80;i++) {
            int v=20+2*i;
            if (mode==1 && i==31) v=255;
            if (mode==2 && i>=30) v-=2*std::min(i-29,8);
            if (mode==3 && i>=30 && i<45) v=255;
            if (mode==4 && i>=30) v+=25;
            s.roi.fill(unsigned(v)*0x10101);
            seq.add(hz*i/165,1,s);
        }
        seq.finish();
        auto n=seq.counts();
        printf("case %d: flash=%d stall=%d jump=%d\n",mode,n[0],n[1],n[2]);
        if (n[0]!=(mode==1) || (mode==2 && n[1]!=1) || (mode==0 && (n[1]||n[2])) ||
            (mode==4 && n[2]!=1)) throw std::runtime_error("detector mismatch");
    }
    // Fixed timestamps separate brightness changes from missing presents.
    for (int length : {6, 48, 80, 81}) {
        Series seq;
        Sample s{};
        for (int t=0;t<=100;t++) {
            s.roi.fill((t>=10 && t<10+length ? 220u : 20u)*0x10101u);
            seq.add(hz*t/1000,1,s);
        }
        seq.finish();
        if(seq.counts()[0] != (length<=80)) throw std::runtime_error("flash duration boundary");
    }
    for (int gap : {24,25,50}) {
        Series seq;
        Sample s{};
        for(int t : {0, 5, gap+5}) {
            s.roi.fill(unsigned(t)*0x10101u);
            seq.add(hz*t/1000,1,s);
        }
        seq.finish();
        if(seq.counts()[1] != (gap>=25)) throw std::runtime_error("stall boundary");
    }
    puts("duration boundaries passed (flash 6/48/80/81 ms, stall 24/25/50 ms)");
}
const char shader[] = R"(
Texture2D<float4> src:register(t0);
RWStructuredBuffer<uint> dst:register(u0);
cbuffer Area:register(b0) { uint4 roi; uint4 screen; }
groupshared float3 sums[64];
[numthreads(8,8,1)]
void main(uint3 group:SV_GroupID,uint3 tid:SV_GroupThreadID,uint id:SV_GroupIndex) {
    uint4 a=group.z==0?screen:roi;
    uint2 lo=a.xy+a.zw*group.xy/uint2(80,45);
    uint2 hi=max(lo+1,a.xy+a.zw*(group.xy+1)/uint2(80,45));
    float3 s=0;
    for(uint y=lo.y+tid.y;y<hi.y;y+=8)
        for(uint x=lo.x+tid.x;x<hi.x;x+=8) s+=src.Load(int3(x,y,0)).rgb;
    sums[id]=s;
    GroupMemoryBarrierWithGroupSync();
    [unroll] for(uint stride=32;stride>0;stride>>=1) {
        if(id<stride) sums[id]+=sums[id+stride];
        GroupMemoryBarrierWithGroupSync();
    }
    if(id==0) {
        uint3 v=(uint3)round(sums[0]*255/((hi.x-lo.x)*(hi.y-lo.y)));
        dst[(group.z*45+group.y)*80+group.x]=v.x|(v.y<<8)|(v.z<<16);
    }
}
)";
struct Capture {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGIOutputDuplication> dup;
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11Buffer> result, read;
    Capture(unsigned x,unsigned y,unsigned w,unsigned h) {
        ComPtr<IDXGIFactory1> factory;
        check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
        ComPtr<IDXGIAdapter1> ad;
        ComPtr<IDXGIOutput> out;
        DXGI_OUTPUT_DESC od{};
        for (UINT i=0;!out;++i) {
            check(factory->EnumAdapters1(i,ad.ReleaseAndGetAddressOf()));
            for (UINT j=0; ;++j) {
                HRESULT hr=ad->EnumOutputs(j,&out);
                if(hr==DXGI_ERROR_NOT_FOUND) break;
                check(hr);
                check(out->GetDesc(&od));
                if(od.AttachedToDesktop && !od.DesktopCoordinates.left && !od.DesktopCoordinates.top) break;
                out.Reset();
            }
        }
        check(D3D11CreateDevice(ad.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,0,nullptr,0,
              D3D11_SDK_VERSION,&device,nullptr,&ctx));
        ComPtr<IDXGIOutput1> out1;
        check(out.As(&out1));
        check(out1->DuplicateOutput(device.Get(),&dup));
        DXGI_OUTDUPL_DESC info{};
        dup->GetDesc(&info);
        auto m=info.ModeDesc;
        if(info.Rotation!=DXGI_MODE_ROTATION_IDENTITY || !w || !h || x>=m.Width || y>=m.Height ||
           w>m.Width-x || h>m.Height-y) throw std::runtime_error("invalid primary ROI or rotation");
        printf("desktop %ux%u, ROI %u %u %u %u\n",m.Width,m.Height,x,y,w,h);
        ComPtr<ID3DBlob> code,error;
        HRESULT hr=D3DCompile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,"main","cs_5_0",0,0,&code,&error);
        if(FAILED(hr) && error) fprintf(stderr,"%s",static_cast<char*>(error->GetBufferPointer()));
        check(hr);
        ComPtr<ID3D11ComputeShader> cs;
        check(device->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&cs));
        ctx->CSSetShader(cs.Get(),nullptr,0);
        D3D11_TEXTURE2D_DESC td{m.Width,m.Height,1,1,DXGI_FORMAT_B8G8R8A8_UNORM,{1,0},
                                D3D11_USAGE_DEFAULT,D3D11_BIND_SHADER_RESOURCE,0,0};
        check(device->CreateTexture2D(&td,nullptr,&texture));
        ComPtr<ID3D11ShaderResourceView> view;
        check(device->CreateShaderResourceView(texture.Get(),nullptr,&view));
        ctx->CSSetShaderResources(0,1,view.GetAddressOf());
        UINT area[]={x,y,w,h,0,0,m.Width,m.Height};
        D3D11_BUFFER_DESC b{sizeof(area),D3D11_USAGE_IMMUTABLE,D3D11_BIND_CONSTANT_BUFFER,0,0,0};
        D3D11_SUBRESOURCE_DATA init{area,0,0};
        ComPtr<ID3D11Buffer> cb;
        check(device->CreateBuffer(&b,&init,&cb));
        ctx->CSSetConstantBuffers(0,1,cb.GetAddressOf());
        b={sizeof(Sample),D3D11_USAGE_DEFAULT,D3D11_BIND_UNORDERED_ACCESS,0,D3D11_RESOURCE_MISC_BUFFER_STRUCTURED,4};
        check(device->CreateBuffer(&b,nullptr,&result));
        ComPtr<ID3D11UnorderedAccessView> uav;
        check(device->CreateUnorderedAccessView(result.Get(),nullptr,&uav));
        ctx->CSSetUnorderedAccessViews(0,1,uav.GetAddressOf(),nullptr);
        b={sizeof(Sample),D3D11_USAGE_STAGING,0,D3D11_CPU_ACCESS_READ,0,0};
        check(device->CreateBuffer(&b,nullptr,&read));
    }
    void frame(Series& seq,Tick start) {
        DXGI_OUTDUPL_FRAME_INFO f{};
        ComPtr<IDXGIResource> resource;
        HRESULT hr=dup->AcquireNextFrame(10,&f,&resource);
        if(hr==DXGI_ERROR_WAIT_TIMEOUT) return;
        check(hr);
        if(f.LastPresentTime.QuadPart<start) { check(dup->ReleaseFrame()); return; }
        ComPtr<ID3D11Texture2D> src;
        check(resource.As(&src));
        ctx->CopyResource(texture.Get(),src.Get());
        ctx->Dispatch(80,45,2);
        ctx->CopyResource(read.Get(),result.Get());
        check(dup->ReleaseFrame());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(ctx->Map(read.Get(),0,D3D11_MAP_READ,0,&mapped));
        Sample s;
        memcpy(&s,mapped.pData,sizeof(s));
        ctx->Unmap(read.Get(),0);
        seq.add(f.LastPresentTime.QuadPart,f.AccumulatedFrames,s);
    }
};
struct Anchor {
    Tick start;
    FILETIME wall;
    Anchor() { start=qpc(); GetSystemTimePreciseAsFileTime(&wall); start=(start+qpc())/2; }
    void write(const char* path,const Series& seq) const {
        FILE* file=nullptr;
        if(fopen_s(&file,path,"wx")!=0) throw std::runtime_error("cannot create new output");
        fprintf(file,"qpc,hz,local_time,ms,accumulated,missed,full_delta,roi_delta,roi_luma,flash_ms,stall_ms,jump\n");
        for(const auto& r:seq.rows) {
            ULARGE_INTEGER ft{};
            ft.LowPart=wall.dwLowDateTime; ft.HighPart=wall.dwHighDateTime;
            ft.QuadPart+=ULONGLONG(ms(r.t-start)*10000.);
            FILETIME utc{ft.LowPart,ft.HighPart},loc{};
            SYSTEMTIME d{};
            FileTimeToLocalFileTime(&utc,&loc); FileTimeToSystemTime(&loc,&d);
            fprintf(file,"%lld,%lld,%04u-%02u-%02u %02u:%02u:%02u.%03u,%.3f,%u,%u,%.4f,%.4f,%.4f,%.3f,%.3f,%d\n",
                r.t,hz,d.wYear,d.wMonth,d.wDay,d.wHour,d.wMinute,d.wSecond,d.wMilliseconds,
                ms(r.t-start),r.accumulated,r.accumulated?r.accumulated-1:0,r.full,r.delta,r.light,r.flash,r.stall,int(r.jump));
        }
        bool failed=ferror(file)!=0;
        if(fclose(file) || failed) throw std::runtime_error("write error");
    }
};
// An opaque, non-activating moving gradient. DwmFlush fences one white presentation.
struct Proof {
    HWND win=nullptr;
    int index=0;
    Tick first=0, white=0, pause=0, end=0;
    ~Proof() { if(win) DestroyWindow(win); }
    void open(int x,int y) {
        win=CreateWindowExW(WS_EX_TOPMOST|WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"STATIC",L"",
              WS_POPUP|WS_VISIBLE,x,y,640,360,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        if(!win) throw std::runtime_error("test window failed");
        UpdateWindow(win);
    }
    void draw() {
        MSG m;
        while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&m);
        HDC dc=GetDC(win);
        int p=index<160 ? index : 320-index;
        for(int i=0;i<16;++i) {
            int v=index==190 ? 255 : 16+p+i*3;
            RECT r{i*40,0,(i+1)*40,360};
            SetDCBrushColor(dc,RGB(v,v,v));
            FillRect(dc,&r,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        }
        ReleaseDC(win,dc);
        GdiFlush();
        if(index==0) first=qpc();
        if(index==190) white=qpc();
        if(index==250) pause=qpc();
        if(index==310) end=qpc();
        ++index;
    }
};
int main(int argc,char** argv) try {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if(argc==2 && std::string(argv[1])=="--verify") { verify(); return 0; }
    bool test=argc==3 && std::string(argv[1])=="--test";
    if(!test && argc!=7) throw std::runtime_error("--verify | --test out.csv | out.csv seconds x y width height");
    DWORD last=inputTime();
    if(GetTickCount()-last<120000) { puts("BUSY: require 120 s idle"); return 3; }
    int x=test?(GetSystemMetrics(SM_CXSCREEN)-640)/2:atoi(argv[3]);
    int y=test?(GetSystemMetrics(SM_CYSCREEN)-360)/2:atoi(argv[4]);
    double seconds=test?10:atof(argv[2]);
    if(!(seconds>0 && seconds<=600)) throw std::runtime_error("duration out of range");
    Capture cap(x,y,test?640:atoi(argv[5]),test?360:atoi(argv[6]));
    Proof proof;
    if(inputTime()!=last) return 3;
    if(test) proof.open(x,y);
    Series seq;
    Anchor clock;
    while(ms(qpc()-clock.start)<seconds*1000) {
        if(inputTime()!=last) { puts("ABORT: input"); return 3; }
        if(test) {
            if(proof.index>310) break;
            if(!proof.pause || ms(qpc()-proof.pause)>=50 || proof.index!=251) proof.draw();
            check(DwmFlush());
        }
        cap.frame(seq,clock.start);
    }
    if(inputTime()!=last) return 3;
    if(seq.rows.empty()) throw std::runtime_error("no desktop updates");
    seq.finish();
    clock.write(argv[test?2:1],seq);
    auto n=seq.counts();
    unsigned missed=0;
    for(const Row& r:seq.rows) if(r.accumulated) missed+=r.accumulated-1;
    printf("%zu rows missed=%u flash=%d stall=%d jump=%d\n",seq.rows.size(),missed,n[0],n[1],n[2]);
    if(std::all_of(seq.rows.begin(),seq.rows.end(),[](const Row& r){return r.light==0;})) {
        fprintf(stderr,"Black ROI throughout. Do not count as a clean run.\n");
        return 4;
    }
    if(test) {
        int smooth=0, smoothRows=0, whites=0;
        bool flash=false,stall=false;
        for(const auto& r:seq.rows) {
            if(r.t>proof.first+hz/5 && r.t<proof.white-hz/10) {
                ++smoothRows;
                if(r.flash || r.stall || r.jump) ++smooth;
            }
            if(r.t>=proof.white && ms(r.t-proof.white)<40 && r.light>245) {
                ++whites;
                flash |= r.flash>0 && r.flash<15;
            }
            if(r.t>=proof.pause && ms(r.t-proof.pause)<100 && r.stall>=40 && r.stall<=80) stall=true;
        }
        printf("smooth=%d/%d whiteFrames=%d flashFound=%d pauseFound=%d\n",smooth,smoothRows,whites,int(flash),int(stall));
        if(!proof.end || smooth || smoothRows<50 || whites!=1 || !flash || !stall) return 2;
    }
    return 0;
} catch(const std::exception& e) { fprintf(stderr,"%s\n",e.what()); return 1; }

