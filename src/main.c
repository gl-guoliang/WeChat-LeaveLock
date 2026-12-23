#define UNICODE
#define _UNICODE
#define COBJMACROS
#include <windows.h>
#include <initguid.h>
#include <uiautomation.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <wtsapi32.h>
#include <strsafe.h>
#include "logic.h"

#define APP L"微信联动锁屏  ·  V1.0"
#define CLS L"WeChatPairLock.v1.Win"
#define BG_DONE (WM_APP+3)
#define TRAY (WM_APP+1)
#define FINISH (WM_APP+2)
enum { TEST=100, BOTH, HIDE, QUIT, SHOW, LOGS, IDLE, RUN, NATIVE, WAKE };
static HWND nativeBox,win,status,combo,runBox,wakeBox;
static NOTIFYICONDATAW ni;
static HFONT regular,heading,bold;
static HBRUSH white;
static UINT restartMsg;
static bool hasTray,locked,hot,armed=true,failed;
static int dpi;
static Job job;
static bool registered,repairing;
static uint64_t pairedUntil;
static enum Result lastResult=NO_CLIENT;
static WCHAR folder[MAX_PATH],logPath[MAX_PATH],ini[MAX_PATH];
static const unsigned intervals[]={0,3,5,10,15};
static const WCHAR *messages[]={
 L"未发现当前会话的微信，请先登录电脑版微信。",
 L"按键尚未松开，已取消发送。请短按后松手。",
 L"桌面已切换，跳过微信操作。",
 L"未确认微信主窗口在前台，未发送 Ctrl + L。",
 L"模拟按键被拒绝或发送不完整，请检查程序权限。",
 L"已发送 Ctrl + L，请在电脑上确认微信是否已锁定。",
 L"等待超时，微信状态未知。",
 L"无法启动微信操作线程。",
 L"检测到多个微信主窗口，请只保留一个再试。"
};
static int px(int v){ return MulDiv(v,dpi,96); }
static bool checked(HWND w){return SendMessageW(w,BM_GETCHECK,0,0)==BST_CHECKED;}
static void note(const WCHAR *msg){
    if(!logPath[0])return;
    HANDLE f=CreateFileW(logPath,FILE_APPEND_DATA,FILE_SHARE_READ,NULL,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    if(f==INVALID_HANDLE_VALUE)return;
    SYSTEMTIME t; GetLocalTime(&t);
    WCHAR line[512]; char bytes[2048]; DWORD n;
    StringCchPrintfW(line,512,L"%04u-%02u-%02u %02u:%02u:%02u  %ls\r\n",
        t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,msg);
    int len=WideCharToMultiByte(CP_UTF8,0,line,-1,bytes,sizeof(bytes),NULL,NULL);
    if(GetFileSize(f,NULL)==0)WriteFile(f,"\xef\xbb\xbf",3,&n,NULL);
    if(len>1)WriteFile(f,bytes,len-1,&n,NULL);
    CloseHandle(f);
}
static bool interactive(void){
    HDESK h=OpenInputDesktop(0,FALSE,DESKTOP_READOBJECTS);
    if(!h)return false;
    WCHAR name[128]; DWORD size;
    bool ok=GetUserObjectInformationW(h,UOI_NAME,name,sizeof(name),&size)
          && !lstrcmpiW(name,L"Default");
    CloseDesktop(h); return ok;
}
static bool isClient(const WCHAR *name){
    return !lstrcmpiW(name,L"WeChat.exe")||!lstrcmpiW(name,L"Weixin.exe");
}
static bool running(void){
    DWORD session,other;
    if(!ProcessIdToSessionId(GetCurrentProcessId(),&session))return false;
    HANDLE snap=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
    if(snap==INVALID_HANDLE_VALUE)return false;
    PROCESSENTRY32W row={.dwSize=sizeof(row)};
    bool found=false;
    for(BOOL more=Process32FirstW(snap,&row);more;more=Process32NextW(snap,&row)){
        if(isClient(row.szExeFile) && ProcessIdToSessionId(row.th32ProcessID,&other) && session==other){
            found=true; break;
        }
    }
    CloseHandle(snap);return found;
}
static bool mainWindow(HWND w){
    DWORD pid=0;
    if(!w||GetWindow(w,GW_OWNER)||!GetWindowThreadProcessId(w,&pid)||pid==GetCurrentProcessId())return false;
    WCHAR cls[128]={0},title[128]={0};
    GetClassNameW(w,cls,128);
    GetWindowTextW(w,title,128);
    bool titled=!lstrcmpW(title,L"微信")||!lstrcmpiW(title,L"WeChat")||!lstrcmpiW(title,L"Weixin");
    bool legacy=!lstrcmpW(cls,L"WeChatMainWndForPC")||!lstrcmpW(cls,L"mmui::MainWindow");
    if(!titled)return false;
    bool qt=!wcsncmp(cls,L"Qt",2)&&wcsstr(cls,L"QWindowIcon");
    if(!(legacy||qt))return false;
    HANDLE p=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    if(!p)return false;
    WCHAR path[1024]; DWORD len=1024;
    BOOL ok=QueryFullProcessImageNameW(p,0,path,&len);
    CloseHandle(p);
    if(!ok)return false;
    WCHAR *base=wcsrchr(path,L'\\');
    if(!base||!isClient(base+1))return false;
    if(qt){
        RECT r; if(!GetWindowRect(w,&r))return false;
        LONG width=r.right-r.left,height=r.bottom-r.top;
        if(width<320||height<400)return false;
    }
    return true;
}
typedef struct { HWND first; bool many; } Search;
static BOOL CALLBACK scan(HWND w,LPARAM value){
    Search *s=(Search*)value;
    if(IsWindowVisible(w)&&mainWindow(w)){
        if(s->first){ s->many=true;return FALSE; }
        s->first=w;
    }
    return TRUE;
}
static bool visibleMain(void){
    Search s={0}; EnumWindows(scan,(LPARAM)&s);
    return s.first!=NULL;
}
#include "menu.h"
static bool released(void){
    const int keys[]={VK_CONTROL,VK_MENU,VK_SHIFT,VK_LWIN,VK_RWIN,'L','W'};
    for(unsigned i=0;i<ARRAYSIZE(keys);i++)if(GetAsyncKeyState(keys[i])&0x8000)return false;
    return true;
}
static bool keys(bool wake, HWND target){
    WORD seq[]={VK_CONTROL,VK_MENU,'W'};
    int count=wake?3:2;
    if(!wake)seq[1]='L';
    INPUT list[6]={0};
    for(int i=0;i<count;i++){
        int up=count*2-1-i;
        list[i].type=list[up].type=INPUT_KEYBOARD;
        list[i].ki.wVk=list[up].ki.wVk=seq[i];
        list[up].ki.dwFlags=KEYEVENTF_KEYUP;
    }
    if(!interactive()||!released()||(wake&&mainWindow(GetForegroundWindow())))return false;
    if(!wake&&(!mainWindow(target)||GetForegroundWindow()!=target||IsIconic(target)||!IsWindowVisible(target)))return false;
    UINT sent=SendInput(count*2,list,sizeof(INPUT));
    if(sent && sent<(UINT)(count*2))SendInput(count,list+count,sizeof(INPUT));
    return sent==(UINT)count*2;
}
static enum Result attempt(bool wake) {
    ULONGLONG start=GetTickCount64(),stable=0;
    while(!released()){
        if(GetTickCount64()-start>=RELEASE_MS)return HELD;
        Sleep(16);
    }
    if(!interactive())return WRONG_DESKTOP;
    if(!running())return NO_CLIENT;
    Search s={0}; EnumWindows(scan,(LPARAM)&s);
    if(s.many)return MULTIPLE;
    if(GetTickCount64()-start>=FOCUS_MS)return EXPIRED;
    ULONGLONG activated=GetTickCount64();
    bool fallback=wake&&s.first;
    if(s.first){
        if(IsIconic(s.first))ShowWindowAsync(s.first,SW_RESTORE);
        if(GetForegroundWindow()!=s.first)SetForegroundWindow(s.first);
    }else if(wake){
        if(mainWindow(GetForegroundWindow()))return NO_FOCUS;
        if(!keys(true,NULL))return INPUT_ERROR;
    }else return NO_FOCUS;
    HWND last=NULL;
    while(GetTickCount64()-start<FOCUS_MS){
        Sleep(25);
        HWND fg=GetForegroundWindow();
        bool correct=fg && (!s.first||fg==s.first) && IsWindowVisible(fg) && !IsIconic(fg) && mainWindow(fg);
        ULONGLONG now=GetTickCount64();
        if(fallback && !correct && now-activated>350 && now-start<FOCUS_MS-400 && !mainWindow(fg)){
            fallback=false;
            if(GetForegroundWindow()==fg && released() && !keys(true,NULL))return INPUT_ERROR;
        }
        if(!correct||fg!=last)stable=now;
        last=correct?fg:NULL;
        if(ready(correct,released(),now-start,now-stable)){
            if(!keys(false,fg))return INPUT_ERROR;
            Sleep(GRACE_MS);
            return SENT;
        }
    }
    return NO_FOCUS;
}
static DWORD WINAPI work(void *arg){
    enum Result r=attempt((UINT_PTR)arg!=0);
    PostMessageW(win,FINISH,r,0);
    return 0;
}
static void systemLock(void){
    failed=!LockWorkStation();
    pairedUntil=failed?0:GetTickCount64()+4500;
    if(failed){
        note(L"Windows 拒绝锁屏请求");
        MessageBoxW(win,L"Windows 锁屏请求失败，请立即按 Win + L 手动锁屏。",APP,MB_ICONERROR|MB_SETFOREGROUND|MB_TOPMOST);
    }else note(L"已请求 Windows 锁屏");
}
static void startJob(bool both){
    bool start=begin(&job,both,GetTickCount64());
    if(!start)return;
    failed=false;
    SetWindowTextW(status,L"正在查找微信，请松开快捷键，暂时不要切换窗口…");
    bool wake=checked(wakeBox)||(repairing&&!visibleMain());
    HANDLE t=CreateThread(NULL,0,work,(void*)(UINT_PTR)wake,0,NULL);
    if(t)CloseHandle(t);
    else PostMessageW(win,FINISH,START_ERROR,0);
    if(!repairing)note(both?L"开始联动锁屏":L"开始单独测试");
}
static bool startup(int change){
    HKEY key;
    const WCHAR *val=L"WeChatPairLock";
    WCHAR exe[MAX_PATH],cmd[MAX_PATH+16],buf[MAX_PATH+16];
    DWORD size=sizeof(buf),type;
    DWORD n=GetModuleFileNameW(NULL,exe,MAX_PATH);
    if(!n||n>=MAX_PATH)return false;
    StringCchPrintfW(cmd,ARRAYSIZE(cmd),L"\"%ls\" /tray",exe);
    if(RegOpenKeyExW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",0,
        change<0?KEY_QUERY_VALUE:KEY_SET_VALUE,&key)!=ERROR_SUCCESS)return false;
    bool ok;
    if(change<0){
        ok=RegQueryValueExW(key,val,NULL,&type,(BYTE*)buf,&size)==ERROR_SUCCESS && type==REG_SZ
            && size==(wcslen(cmd)+1)*sizeof(WCHAR)&&!memcmp(cmd,buf,size);
    }else if(change)ok=RegSetValueExW(key,val,0,REG_SZ,(BYTE*)cmd,(DWORD)((wcslen(cmd)+1)*sizeof(WCHAR)))==ERROR_SUCCESS;
    else ok=RegDeleteValueW(key,val)==ERROR_SUCCESS;
    RegCloseKey(key);return ok;
}
static void show(void){
    ShowWindow(win,SW_RESTORE);SetForegroundWindow(win);
}
static void tray(void){
    hasTray=Shell_NotifyIconW(NIM_ADD,&ni)!=0;
    if(!hasTray)show();
}
static HWND item(const WCHAR *cls,const WCHAR *text,DWORD style,int x,int y,int w,int h,int id,HFONT f){
    HWND ctl=CreateWindowExW(0,cls,text,WS_VISIBLE|WS_CHILD|style,px(x),px(y),px(w),px(h),win,
        (HMENU)(UINT_PTR)id,GetModuleHandleW(NULL),NULL);
    SendMessageW(ctl,WM_SETFONT,(WPARAM)f,TRUE);return ctl;
}
static HFONT font(int size,int weight){
    return CreateFontW(-px(size),0,0,0,weight,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Microsoft YaHei UI");
}
static void ui(void){
    regular=font(15,400);bold=font(16,600);heading=font(26,700);
    white=(HBRUSH)GetStockObject(WHITE_BRUSH);
    item(L"STATIC",L"微信联动锁屏",0,24,17,235,40,0,heading);
    item(L"STATIC",hot?L"Ctrl + Alt + L   ·   已启用":L"热键冲突，请用下方按钮",SS_RIGHT,240,28,252,28,0,bold);
    item(L"STATIC",L"Win + L 先锁电脑。若后台锁微信未确认，解锁后会尝试补锁。",0,24,68,472,28,0,regular);
    item(L"BUTTON",L"1    只锁微信",WS_TABSTOP,24,108,224,50,TEST,bold);
    item(L"BUTTON",L"2    锁微信和电脑",WS_TABSTOP,264,108,228,50,BOTH,bold);
    status=item(L"STATIC",hot?L"就绪。请确认微信的锁定快捷键为 Ctrl + L。":L"Ctrl + Alt + L 注册失败。请使用按钮或托盘菜单。",0,24,176,470,45,0,regular);
    item(L"STATIC",L"无操作时联动锁屏",0,24,232,212,26,0,bold);
    combo=item(L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,264,229,228,170,IDLE,regular);
    const WCHAR *options[]={L"关闭（默认）",L"3 分钟",L"5 分钟",L"10 分钟",L"15 分钟"};
    for(unsigned i=0;i<ARRAYSIZE(options);i++)SendMessageW(combo,CB_ADDSTRING,0,(LPARAM)options[i]);
    unsigned idx=ini[0]?GetPrivateProfileIntW(L"settings",L"idle",0,ini):0;
    SendMessageW(combo,CB_SETCURSEL,idx<ARRAYSIZE(options)?idx:0,0);
    wakeBox=item(L"BUTTON",L"激活失败或在托盘时尝试用 Ctrl + Alt + W 唤醒",BS_AUTOCHECKBOX|WS_TABSTOP,24,272,465,28,WAKE,regular);
    runBox=item(L"BUTTON",L"登录 Windows 后自动启动并收进托盘",BS_AUTOCHECKBOX|WS_TABSTOP,24,307,465,28,RUN,regular);
    SendMessageW(runBox,BM_SETCHECK,startup(-1),0);
    SendMessageW(wakeBox,BM_SETCHECK,!ini[0]||GetPrivateProfileIntW(L"settings",L"wake",1,ini)!=0,0);
    nativeBox=item(L"BUTTON",registered?L"跟随 Win + L 等系统锁屏，必要时解锁后补锁（实验）":L"系统锁屏通知不可用，请使用联动按钮",BS_AUTOCHECKBOX|WS_TABSTOP,24,342,475,28,NATIVE,regular);
    EnableWindow(nativeBox,registered);
    SendMessageW(nativeBox,BM_SETCHECK,registered&&(!ini[0]||GetPrivateProfileIntW(L"settings",L"native",1,ini)!=0),0);
    item(L"STATIC",L"解锁时聊天可能短暂可见。需先锁微信时请使用上方联动按钮。",0,24,382,475,40,0,regular);
    item(L"BUTTON",L"打开日志目录",WS_TABSTOP,24,428,140,36,LOGS,regular);
    item(L"BUTTON",L"收进托盘",WS_TABSTOP,232,428,128,36,HIDE,regular);
    item(L"BUTTON",L"退出程序",WS_TABSTOP,374,428,118,36,QUIT,regular);
}
static LRESULT CALLBACK proc(HWND h,UINT msg,WPARAM w,LPARAM l){
    if(restartMsg&&msg==restartMsg){tray();return 0;}
    switch(msg){
    case WM_CTLCOLORSTATIC:
        SetBkMode((HDC)w,TRANSPARENT);
        SetTextColor((HDC)w,(HWND)l==status?RGB(0,102,90):RGB(25,43,58));
        return (LRESULT)white;
    case WM_HOTKEY: if(w==1)startJob(true);return 0;
    case BG_DONE:{
        static const WCHAR *const report[]={
            L"锁屏期间未找到可用菜单，等待解锁后补锁。",
            L"已打开微信菜单，未找到锁定项，等待补锁。",
            L"已调用锁定菜单，未确认锁定页，等待补锁。",
            L"锁屏期间已检测到微信解锁按钮，跳过补锁。",
            L"多个微信窗口，已跳过本次联动。",
            L"未发现微信进程，跳过本次联动。"};
        if(!locked||!current((LONG)l)||w>=ARRAYSIZE(report))return 0;
        bgResult(&cycle,(enum BgResult)w);
        note(report[w]);SetWindowTextW(status,report[w]);
        return 0;
    }
    case WM_WTSSESSION_CHANGE:
        if(w==WTS_SESSION_LOCK&&!locked){
            locked=true;
            LONG id=InterlockedIncrement(&cycleId);
            bool own=pairedUntil&&GetTickCount64()<=pairedUntil;
            pairedUntil=0;
            onLock(&cycle,checked(nativeBox),own&&lastResult==SENT);
            job.both=false;
            if(cycle.pending){
                note(L"收到系统锁屏通知，尝试调用微信锁定菜单");
                launchBackground(id);
            }else note(L"收到系统锁屏通知，本次无需额外处理");
        }
        if(w==WTS_SESSION_UNLOCK&&locked){
            locked=false;armed=true;InterlockedIncrement(&cycleId);
            onReturn(&cycle,GetTickCount64());
            if(cycle.waitDesktop)note(L"收到解锁通知，等待桌面可用");
        }
        return 0;
    case WM_TIMER:{
        if(!locked&&cycle.waitDesktop){
            enum Task next=recovery(&cycle,checked(nativeBox),!job.busy&&interactive()&&released(),GetTickCount64());
            if(next==RETRY){
                note(L"开始解锁后补锁，仅操作微信");
                repairing=true;startJob(false);
            }else if(next==GIVE_UP){
                note(L"桌面恢复超时，未能补锁。");SetWindowTextW(status,L"补锁超时，请手动检查微信。");show();
            }
        }
        if(due(&job,GetTickCount64(),false)){lastResult=EXPIRED;systemLock();note(L"等待微信超时，已优先处理电脑锁屏");}
        if(w==2&&!locked&&!job.busy&&!cycle.waitDesktop){
            int i=(int)SendMessageW(combo,CB_GETCURSEL,0,0);
            LASTINPUTINFO li={sizeof(li),0};
            if(i>=0 && i<(int)ARRAYSIZE(intervals) && GetLastInputInfo(&li)
                && idleTrigger(intervals[i],GetTickCount()-li.dwTime,&armed) && interactive())startJob(true);
        }
        return 0;
    }
    case FINISH:{
        if(!job.busy||w>=ARRAYSIZE(messages))return 0;
        lastResult=(enum Result)w;
        if(due(&job,GetTickCount64(),true))systemLock();
        if(repairing){
            repairing=false;
            if(!locked&&w!=SENT&&w!=NO_CLIENT){note(L"补锁未完成，请手动检查");show();}
        }
        job.busy=false;
        note(messages[w]);
        SetWindowTextW(status,failed?L"Windows 锁屏请求失败，请手动锁屏。":messages[w]);
        return 0;
    }
    case TRAY:
        if(l==WM_LBUTTONUP)show();
        if(l==WM_RBUTTONUP){
            POINT p;GetCursorPos(&p);HMENU m=CreatePopupMenu();
            AppendMenuW(m,0,SHOW,L"打开面板");
            AppendMenuW(m,0,BOTH,L"锁微信和电脑");
            AppendMenuW(m,0,QUIT,L"退出程序");
            SetForegroundWindow(h);
            TrackPopupMenu(m,TPM_RIGHTBUTTON,p.x,p.y,0,h,NULL);
            PostMessageW(h,WM_NULL,0,0);DestroyMenu(m);
        }return 0;
    case WM_COMMAND:
        switch(LOWORD(w)){
        case SHOW:show();break;
        case HIDE:SendMessageW(h,WM_CLOSE,0,0);break;
        case TEST:if(!job.busy)startJob(false);break;
        case BOTH:startJob(true);break;
        case LOGS:
            if(!folder[0]||(INT_PTR)ShellExecuteW(h,L"open",folder,NULL,NULL,SW_SHOW)<=32)
                SetWindowTextW(status,L"无法打开本地日志目录。");
            break;
        case RUN:
            if(!startup(checked(runBox))){
                SendMessageW(runBox,BM_SETCHECK,startup(-1),0);
                SetWindowTextW(status,L"无法修改当前用户的自启动设置。");
            }
            break;
        case NATIVE:case WAKE:case IDLE:{
            if(LOWORD(w)==IDLE&&HIWORD(w)!=CBN_SELCHANGE)break;
            WCHAR v[16];StringCchPrintfW(v,16,L"%d",(int)SendMessageW(combo,CB_GETCURSEL,0,0));
            if(!ini[0]||!WritePrivateProfileStringW(L"settings",L"idle",v,ini)||
               (registered&&!WritePrivateProfileStringW(L"settings",L"native",checked(nativeBox)?L"1":L"0",ini))||
               !WritePrivateProfileStringW(L"settings",L"wake",checked(wakeBox)?L"1":L"0",ini))
                SetWindowTextW(status,L"设置仅本次生效，无法保存到本地。");
            break;
        }
        case QUIT:
            if(job.busy){SetWindowTextW(status,L"操作进行中，请稍后退出。");break;}
            DestroyWindow(h);break;
        }return 0;
    case WM_CLOSE:
        if(hasTray)ShowWindow(h,SW_HIDE);
        else if(!job.busy)DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        Shell_NotifyIconW(NIM_DELETE,&ni);
        UnregisterHotKey(h,1); WTSUnRegisterSessionNotification(h);PostQuitMessage(0);return 0;
    }
    return DefWindowProcW(h,msg,w,l);
}
int WINAPI wWinMain(HINSTANCE inst,HINSTANCE prev,PWSTR cmd,int mode){
    (void)prev;(void)mode;
    HWND existing=FindWindowW(CLS,NULL);
    if(existing){win=existing;show();return 0;}
    HANDLE mutex=CreateMutexW(NULL,FALSE,L"Local\\WeChatPairLock.v1.Instance");
    if(!mutex||GetLastError()==ERROR_ALREADY_EXISTS)return 1;
    SetProcessDPIAware();
    HDC dc=GetDC(NULL);dpi=GetDeviceCaps(dc,LOGPIXELSX);ReleaseDC(NULL,dc);
    WCHAR local[MAX_PATH];
    if(SUCCEEDED(SHGetFolderPathW(NULL,CSIDL_LOCAL_APPDATA,NULL,0,local))&&wcslen(local)<MAX_PATH-40){
        StringCchPrintfW(folder,MAX_PATH,L"%ls\\WeChatPairLock",local);
        if(CreateDirectoryW(folder,NULL)||GetLastError()==ERROR_ALREADY_EXISTS){
            StringCchPrintfW(logPath,MAX_PATH,L"%ls\\events.log",folder);
            StringCchPrintfW(ini,MAX_PATH,L"%ls\\options.ini",folder);
        }else folder[0]=0;
    }
    HICON icon=LoadIconW(inst,MAKEINTRESOURCEW(1));
    if(!icon)icon=LoadIconW(NULL,IDI_APPLICATION);
    WNDCLASSW wc={.hInstance=inst,.lpfnWndProc=proc,.hCursor=LoadCursorW(NULL,IDC_ARROW),
        .lpszClassName=CLS,.hIcon=icon,.hbrBackground=(HBRUSH)GetStockObject(WHITE_BRUSH)};
    if(!RegisterClassW(&wc))return 1;
    RECT r={0,0,px(516),px(485)};
    DWORD style=WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX;
    AdjustWindowRect(&r,style,FALSE);
    win=CreateWindowExW(0,CLS,APP,style,CW_USEDEFAULT,CW_USEDEFAULT,r.right-r.left,r.bottom-r.top,NULL,NULL,inst,NULL);
    if(!win)return 1;
    hot=RegisterHotKey(win,1,MOD_CONTROL|MOD_ALT|MOD_NOREPEAT,'L')!=0;
    registered=WTSRegisterSessionNotification(win,NOTIFY_FOR_THIS_SESSION)!=0;
    ui();
    if(!registered)note(L"系统锁屏通知注册失败");
    restartMsg=RegisterWindowMessageW(L"TaskbarCreated");
    ni.cbSize=sizeof(ni);ni.hWnd=win;ni.uID=1;ni.hIcon=icon;
    ni.uFlags=NIF_ICON|NIF_MESSAGE|NIF_TIP;ni.uCallbackMessage=TRAY;
    StringCchCopyW(ni.szTip,ARRAYSIZE(ni.szTip),hot?L"微信联动锁屏  |  Ctrl + Alt + L":L"微信联动锁屏  |  热键不可用");
    tray();

    if(!SetTimer(win,1,100,NULL)||!SetTimer(win,2,1000,NULL)){
        MessageBoxW(win,L"计时器不可用，程序将退出。",APP,MB_ICONERROR);DestroyWindow(win);return 1;
    }
    if(lstrcmpiW(cmd,L"/tray")||!hot||!hasTray)ShowWindow(win,SW_SHOW);
    MSG m;
    while(GetMessageW(&m,NULL,0,0)>0){
        if(m.message==WM_KEYDOWN&&m.wParam==VK_TAB){
            HWND next=GetNextDlgTabItem(win,GetFocus(),GetKeyState(VK_SHIFT)<0);
            if(next)SetFocus(next);
        }else {TranslateMessage(&m);DispatchMessageW(&m);}
    }
    DeleteObject(regular);DeleteObject(heading);DeleteObject(bold);CloseHandle(mutex);return 0;
}
