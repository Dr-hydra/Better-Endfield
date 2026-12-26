#pragma once
#include "author_assets.h"
#include <wrl.h>
#include <WebView2.h>
#include <shlwapi.h>
#include <filesystem>
#include <map>
#include <functional>
#include <optional>

namespace BetterEndfieldNext::CustomModel::ModelOverlay {
using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

// Only the embedded first-party document can send commands. Artwork is served
// by opaque URLs, never by mounting the model directory as a web origin.
class WebPanel {
    ComPtr<ICoreWebView2Environment> env;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> view;
    RECT bounds{};
    int appliedZoom=0;
    PanelStartup startup;
    HWND hwnd=nullptr;

    bool Active() const {return hwnd&&!startup.Closed();}
    bool Check(HRESULT hr,const char* step){
        if(FAILED(hr)) Fail(step,hr);
        return SUCCEEDED(hr);
    }
    static std::string Embedded(int id){
        const auto res=FindResourceW(nullptr,MAKEINTRESOURCEW(id),RT_RCDATA);
        if(!res)return {};
        const auto raw=LockResource(LoadResource(nullptr,res));
        return raw?std::string(static_cast<const char*>(raw),SizeofResource(nullptr,res)):std::string{};
    }
    static IStream* Memory(const std::string& text){
        return text.empty()?nullptr:SHCreateMemStream(reinterpret_cast<const BYTE*>(text.data()),static_cast<UINT>(text.size()));
    }
    HRESULT Resource(ICoreWebView2WebResourceRequestedEventArgs* args) {
        ComPtr<ICoreWebView2WebResourceRequest> request;
        LPWSTR uri=nullptr;
        if(FAILED(args->get_Request(&request))||FAILED(request->get_Uri(&uri))) return E_FAIL;
        std::wstring url(uri);
        CoTaskMemFree(uri);
        ComPtr<IStream> stream;
        std::wstring mime=L"text/plain",headers=L"Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n";
        if(url==L"https://panel.invalid/"){
            stream.Attach(Memory(Embedded(101)));
            if(!stream) Fail("embedded panel",HRESULT_FROM_WIN32(ERROR_RESOURCE_DATA_NOT_FOUND));
            mime=L"text/html; charset=utf-8";
            headers+=L"Content-Security-Policy: default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; img-src https://art.invalid; frame-src https://author.invalid; base-uri 'none'\r\n";
        }else if(const auto it=images.find(url);it!=images.end()){
            mime=it->second.extension()==L".webp"?L"image/webp":L"image/png";
            SHCreateStreamOnFileEx(it->second.c_str(),STGM_READ|STGM_SHARE_DENY_NONE,0,FALSE,nullptr,&stream);
        }else if(!authorBase.empty()&&url.starts_with(authorBase)){
            auto relative=url.substr(authorBase.size());
            const auto query=relative.find_first_of(L"?#");
            if(query!=relative.npos)relative.resize(query);
            if(relative.find(L"%00")==relative.npos&&SUCCEEDED(UrlUnescapeW(relative.data(),nullptr,nullptr,URL_UNESCAPE_INPLACE|URL_UNESCAPE_AS_UTF8))){
                relative.resize(wcslen(relative.c_str()));
                const auto path=AuthorFile(authorPackage,relative);
                if(!path.empty()&&relative==L"index.html"){
                    std::ifstream input(path,std::ios::binary);
                    std::string html((std::istreambuf_iterator<char>(input)),{});
                    if(!html.empty()){
                        const auto sdk=Embedded(102);
                        const auto prefix="<!doctype html><meta charset=utf-8><script>"+sdk+"</script>";
                        if(!sdk.empty())stream.Attach(Memory(prefix+html));
                    }
                    mime=L"text/html; charset=utf-8";
                    headers+=L"Content-Security-Policy: sandbox allow-scripts; default-src 'none'; script-src 'unsafe-inline' https://author.invalid; style-src 'unsafe-inline' https://author.invalid; img-src data: blob: https://author.invalid; font-src data: https://author.invalid; frame-ancestors https://panel.invalid; form-action 'none'; base-uri 'none'\r\n";
                }else if(!path.empty()){
                    mime=AuthorMime(path);
                    headers+=L"Access-Control-Allow-Origin: *\r\n";
                    SHCreateStreamOnFileEx(path.c_str(),STGM_READ|STGM_SHARE_DENY_NONE,0,FALSE,nullptr,&stream);
                }
            }
        }
        ComPtr<ICoreWebView2WebResourceResponse> response;
        headers+=L"Content-Type: "+mime+L"\r\n";
        HRESULT hr=env->CreateWebResourceResponse(stream.Get(),stream?200:404,stream?L"OK":L"Not Found",
            headers.c_str(),&response);
        if(SUCCEEDED(hr))hr=args->put_Response(response.Get());
        if(url==L"https://panel.invalid/")Check(hr,"serve panel");
        return hr;
    }
    HRESULT Connect(ICoreWebView2Controller* c) {
        if(!c||!hwnd) return E_FAIL;
        controller=c;
        RECT initial{};GetClientRect(hwnd,&initial);
        HRESULT hr=c->put_IsVisible(FALSE);
        if(FAILED(hr)) return hr;
        if(FAILED(hr=c->put_Bounds(initial))) return hr;
        if(FAILED(hr=c->get_CoreWebView2(&view))) return hr;
        ComPtr<ICoreWebView2Settings> settings;
        if(FAILED(hr=view->get_Settings(&settings)))return hr;
        if(FAILED(hr=settings->put_IsScriptEnabled(TRUE)))return hr;
        if(FAILED(hr=settings->put_IsWebMessageEnabled(TRUE)))return hr;
        settings->put_AreDefaultContextMenusEnabled(FALSE);
        settings->put_AreDevToolsEnabled(FALSE);
        settings->put_AreDefaultScriptDialogsEnabled(FALSE);
        settings->put_IsZoomControlEnabled(FALSE);
        settings->put_AreHostObjectsAllowed(FALSE);
        EventRegistrationToken token{};
        // The older filter misses subresources issued by out-of-process frames.
        ComPtr<ICoreWebView2_22> frames;
        authorSupported=SUCCEEDED(view.As(&frames))&&SUCCEEDED(
            frames->AddWebResourceRequestedFilterWithRequestSourceKinds(L"*",COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL,
                COREWEBVIEW2_WEB_RESOURCE_REQUEST_SOURCE_KINDS_ALL));
        if(!authorSupported&&FAILED(hr=view->AddWebResourceRequestedFilter(L"*",COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL)))return hr;
        hr=view->add_PermissionRequested(Callback<ICoreWebView2PermissionRequestedEventHandler>(
            [](ICoreWebView2*,ICoreWebView2PermissionRequestedEventArgs* a){
                return a->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);
            }).Get(),&token);
        if(FAILED(hr))return hr;
        hr=view->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(
            [](ICoreWebView2*,ICoreWebView2NewWindowRequestedEventArgs* a){return a->put_Handled(TRUE);}).Get(),&token);
        if(FAILED(hr))return hr;
        hr=view->add_FrameNavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
            [this](ICoreWebView2*,ICoreWebView2NavigationStartingEventArgs* a){
                LPWSTR uri=nullptr;
                const bool ok=SUCCEEDED(a->get_Uri(&uri))&&uri&&!authorBase.empty()&&authorBase+L"index.html"==uri;
                CoTaskMemFree(uri);
                return a->put_Cancel(!ok);
            }).Get(),&token);
        if(FAILED(hr))return hr;
        hr=view->add_WebResourceRequested(Callback<ICoreWebView2WebResourceRequestedEventHandler>(
            [this](ICoreWebView2*,ICoreWebView2WebResourceRequestedEventArgs* a){return Resource(a);}).Get(),&token);
        if(FAILED(hr))return hr;
        hr=view->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
            [](ICoreWebView2*,ICoreWebView2NavigationStartingEventArgs* a){
                LPWSTR uri=nullptr;
                if(SUCCEEDED(a->get_Uri(&uri))&&uri&&wcscmp(uri,L"https://panel.invalid/")) a->put_Cancel(TRUE);
                CoTaskMemFree(uri);return S_OK;
            }).Get(),&token);
        if(FAILED(hr))return hr;
        hr=view->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>(
            [this](ICoreWebView2*,ICoreWebView2WebMessageReceivedEventArgs* a){
                LPWSTR source=nullptr;
                const bool trusted=SUCCEEDED(a->get_Source(&source))&&source&&wcscmp(source,L"https://panel.invalid/")==0;
                CoTaskMemFree(source);
                if(!trusted)return S_OK;
                LPWSTR json=nullptr;
                if(Active()&&SUCCEEDED(a->get_WebMessageAsJson(&json))&&json){
                    try {dispatch(json);}
                    catch(const std::exception&) {if(!Ready())Fail("initial panel data",E_FAIL);}
                    CoTaskMemFree(json);
                }
                return S_OK;
            }).Get(),&token);
        if(FAILED(hr))return hr;
        hr=view->add_NavigationCompleted(Callback<ICoreWebView2NavigationCompletedEventHandler>(
            [this](ICoreWebView2*,ICoreWebView2NavigationCompletedEventArgs* a){
                BOOL ok=FALSE;
                if(!Active()||Ready())return S_OK;
                if(!Check(a->get_IsSuccess(&ok),"panel navigation status"))return S_OK;
                if(!ok){
                    COREWEBVIEW2_WEB_ERROR_STATUS status=COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN;
                    a->get_WebErrorStatus(&status);
                    Fail("panel navigation",E_FAIL,static_cast<int>(status));
                }
                return S_OK;
            }).Get(),&token);
        if(FAILED(hr))return hr;
        hr=view->add_ProcessFailed(Callback<ICoreWebView2ProcessFailedEventHandler>(
            [this](ICoreWebView2*,ICoreWebView2ProcessFailedEventArgs* a){
                COREWEBVIEW2_PROCESS_FAILED_KIND kind{};
                // A recoverable GPU or child-frame restart must not replace the whole panel.
                if(Active()&&SUCCEEDED(a->get_ProcessFailedKind(&kind))&&
                   (kind==COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED||
                    kind==COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED||
                    (!Ready()&&kind==COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_UNRESPONSIVE))){
                    Fail("WebView2 process exited",E_FAIL,static_cast<int>(kind));
                }
                return S_OK;
            }).Get(),&token);
        if(FAILED(hr))return hr;
        return view->Navigate(L"https://panel.invalid/");
    }
public:
    bool authorSupported=false;
    std::filesystem::path authorPackage;
    std::wstring authorBase;
    std::function<void(const wchar_t*)> dispatch;
    struct Failure {const char* step; HRESULT result; int detail;};
    std::optional<Failure> failure;
    void Fail(const char* step,HRESULT result,int detail=-1){
        if(startup.Closed())return;
        startup.Close();
        failure=Failure{step,result,detail};
    }
    bool Ready() const {return startup.Ready();}
    void Rendered(){startup.Rendered();}
    std::map<std::wstring,std::filesystem::path> images;
    void Start(HWND window,const std::filesystem::path& profile){
        if(!startup.Begin())return;
        hwnd=window;
        const auto created=CreateCoreWebView2EnvironmentWithOptions(nullptr,profile.c_str(),nullptr,
            Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [this](HRESULT hr,ICoreWebView2Environment* e){
                if(!Active())return S_OK;
                if(FAILED(hr)||!e){
                    Fail("environment",FAILED(hr)?hr:E_POINTER);
                    return S_OK;
                }
                env=e;
                const auto requested=e->CreateCoreWebView2Controller(hwnd,
                    Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                    [this](HRESULT result,ICoreWebView2Controller* c){
                        if(!Active())return S_OK;
                        if(FAILED(result)||!c)Fail("controller",FAILED(result)?result:E_POINTER);
                        else Check(Connect(c),"connect panel");
                        return S_OK;
                    }).Get());
                Check(requested,"create controller");
                return S_OK;
            }).Get());
        Check(created,"create environment");
    }
    bool Layout(int zoom){
        if(!Ready())return false;
        RECT r{};GetClientRect(hwnd,&r);
        if(!EqualRect(&r,&bounds)||zoom!=appliedZoom){
            if(!Check(controller->SetBoundsAndZoomFactor(r,zoom/100.),"position panel"))return false;
            bounds=r;appliedZoom=zoom;
        }
        return Check(controller->put_IsVisible(TRUE),"show panel");
    }
    void Send(const std::string& json){
        if(!Active())return;
        if(Check(view->PostWebMessageAsJson(Win32Overlay::Wide(json).c_str()),"send panel data"))startup.Sent();
    }
    void Close(){
        startup.Close();
        hwnd=nullptr;
        if(controller)controller->Close();
        view.Reset();controller.Reset();env.Reset();
    }
};
}
