// No WuYou host, shell calls or windows. The two recipients are synthetic callbacks.
#include "shell/patient_call.h"
#include "log.h"
#include <atomic>
#include <cstdio>
#include <cstdarg>
#include <memory>

namespace wuyou {
void Log(const wchar_t* format, ...) {
    va_list args;
    va_start(args,format);
    wchar_t text[512]{};
    vswprintf_s(text,format,args);
    va_end(args);
    std::fwprintf(stderr,L"%ls\n",text);
}
}
using namespace wuyou;
int main() {
    PatientHere();
    std::puts("recipient,limit_ms,elapsed_ms,refused_ms,independent_ms,after_release_ms,callbacks");
    for (auto dest : {PatientTo::Explorer,PatientTo::Windows}) {
        const auto other=dest==PatientTo::Explorer ? PatientTo::Windows : PatientTo::Explorer;
        auto gate=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        if (!gate) return 1;
        auto n=std::make_shared<std::atomic<int>>(0);
        const double start=ClockMs();
        const bool ok=PatientCall(L"synthetic blocked",[=] {
            if (WaitForSingleObject(gate,15000)==WAIT_OBJECT_0) ++*n;
        },dest);
        const double end=ClockMs();
        if (ok || PatientCallUnderWay() || *n!=0) return 2;
        if (PatientCall(L"same recipient",[n] { *n+=100; },dest)) return 3;
        const double refused=ClockMs();
        if (!PatientCall(L"independent",[n] { *n+=10; },other) || *n!=10) return 4;
        const double before=ClockMs();
        SetEvent(gate);
        bool again=false;
        while (!again && ClockMs()-before<3000) {
            Sleep(1);
            again=PatientCall(L"retry",[n] { *n+=1000; },dest);
        }
        const double finish=ClockMs();
        if (!again || *n!=1011 || PatientCallUnderWay()) return 5;
        CloseHandle(gate);
        std::printf("%s,%.0f,%.3f,%.3f,%.3f,%.3f,%d\n",dest==PatientTo::Explorer?"Explorer":"Windows",
            kPatientMostMs[size_t(dest)],end-start,refused-end,before-refused,finish-before,n->load());
    }
}
