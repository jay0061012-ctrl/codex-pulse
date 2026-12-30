#include "app.hpp"
#include <objidl.h>
#include <gdiplus.h>
#include <shellapi.h>
#include <algorithm>
#include <string_view>

int WINAPI wWinMain(HINSTANCE,HINSTANCE,LPWSTR,int){
    int count=0;
    auto args=CommandLineToArgvW(GetCommandLineW(),&count);
    auto has=[&](std::wstring_view what){
        for(int i=1;i<count;++i)if(args[i]==what)return true;
        return false;
    };
    const bool launched=has(L"--with-codex"),background=launched||has(L"--background")||has(L"--tray");
    const bool bind=has(L"--bind-codex"),unbind=has(L"--unbind-codex"),check=has(L"--check-codex");
    if(args)LocalFree(args);
    const auto ole=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    if(count==2&&(bind||unbind||check)){
        int result=2;
        try{
            if(!check)pulse::CodexStartup::Configure(bind);
            result=pulse::CodexStartup::Enabled()==!unbind?0:1;
        }catch(...){}
        if(SUCCEEDED(ole))CoUninitialize();return result;
    }
    HANDLE lock=CreateMutexW(nullptr,TRUE,L"Local\\CodexPulse_Dashboard_v1");
    const bool first=lock&&GetLastError()!=ERROR_ALREADY_EXISTS;
    HANDLE wake=CreateEventW(nullptr,FALSE,FALSE,L"Local\\CodexPulse_Open_v1");
    int result=0;
    if(!first){if(!background&&wake)SetEvent(wake);}
    else{
        Gdiplus::GdiplusStartupInput params;ULONG_PTR gdip=0;
        if(Gdiplus::GdiplusStartup(&gdip,&params,nullptr)==Gdiplus::Ok){
            try{pulse::App app;result=app.run(wake,background,launched);}
            catch(const std::exception& e){
                if(!background)MessageBoxW(nullptr,(L"面板未能正常打开。\n"+pulse::ui::fromUtf8(e.what())).c_str(),L"Codex Pulse",MB_OK|MB_ICONINFORMATION);
                result=1;
            }
            Gdiplus::GdiplusShutdown(gdip);
        }else result=2;
        ReleaseMutex(lock);
    }
    if(wake)CloseHandle(wake);
    if(lock)CloseHandle(lock);
    if(SUCCEEDED(ole))CoUninitialize();
    return result;
}
