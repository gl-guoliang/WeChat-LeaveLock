#pragma once
/* All COM work runs off the GUI thread. No keyboard input on the locked desktop. */
typedef IUIAutomationElement Element;
typedef IUIAutomationCondition Condition;
static volatile LONG cycleId,workerLive;
static Cycle cycle;
static bool current(LONG id){return InterlockedCompareExchange(&cycleId,0,0)==id;}
static Element *byName(IUIAutomation *u,Element *root,int kind,const WCHAR *const names[]){
    Condition *type=NULL,*any=NULL,*match=NULL;
    Element *result=NULL;
    VARIANT v={.vt=VT_I4};v.lVal=kind;
    if(FAILED(IUIAutomation_CreatePropertyCondition(u,UIA_ControlTypePropertyId,v,&type)))return NULL;
    for(int i=0;names[i];i++){
        Condition *cond=NULL,*combined=NULL;
        v.vt=VT_BSTR; v.bstrVal=SysAllocString(names[i]);
        if(!v.bstrVal)break;
        HRESULT hr=IUIAutomation_CreatePropertyCondition(u,UIA_NamePropertyId,v,&cond);
        SysFreeString(v.bstrVal);
        if(FAILED(hr)||!cond)continue;
        if(!any){any=cond;continue;}
        IUIAutomation_CreateOrCondition(u,any,cond,&combined);
        IUIAutomationCondition_Release(cond);
        if(combined){IUIAutomationCondition_Release(any);any=combined;}
    }
    if(any){
        IUIAutomation_CreateAndCondition(u,type,any,&match);
        if(match){
            IUIAutomationElement_FindFirst(root,TreeScope_Descendants,match,&result);
            IUIAutomationCondition_Release(match);
        }
        IUIAutomationCondition_Release(any);
    }
    IUIAutomationCondition_Release(type);
    return result;
}
static bool invokeControl(Element *e,DWORD pid,HWND main,LONG id,bool sidebar){
    int owner=0;
    if(!e||!current(id)||FAILED(IUIAutomationElement_get_CurrentProcessId(e,&owner))||(DWORD)owner!=pid)return false;
    if(sidebar){
        RECT r,frame;
        if(FAILED(IUIAutomationElement_get_CurrentBoundingRectangle(e,&r))||!GetWindowRect(main,&frame)
           ||r.right<=r.left||r.bottom<=r.top||r.left<frame.left||r.top<frame.top
           ||r.left>frame.left+(frame.right-frame.left)/4||r.bottom>frame.bottom
           ||r.top<(frame.bottom+frame.top)/2)return false;
    }
    IUIAutomationInvokePattern *pattern=NULL;
    if(FAILED(IUIAutomationElement_GetCurrentPatternAs(e,UIA_InvokePatternId,&IID_IUIAutomationInvokePattern,(void**)&pattern))||!pattern)return false;
    bool ok=current(id)&&SUCCEEDED(IUIAutomationInvokePattern_Invoke(pattern));
    IUIAutomationInvokePattern_Release(pattern);
    return ok;
}
typedef struct {DWORD pid;HWND main,items[16];int count;} Popups;
static BOOL CALLBACK popups(HWND w,LPARAM ctx){
    Popups *p=(Popups*)ctx;
    DWORD owner=0;GetWindowThreadProcessId(w,&owner);
    if(w!=p->main&&owner==p->pid&&IsWindowVisible(w)&&(GetWindowLongPtrW(w,GWL_STYLE)&WS_POPUP))
        p->items[p->count++]=w;
    return p->count<16;
}
static bool verifyPage(IUIAutomation *u,Element *root){
    static const WCHAR *const labels[]={L"在手机解锁",L"在手机上解锁",L"Unlock on phone",L"Unlock on Phone",NULL};
    Element *e=byName(u,root,UIA_ButtonControlTypeId,labels);
    if(!e)return false;
    BOOL hidden=TRUE;
    HRESULT hr=IUIAutomationElement_get_CurrentIsOffscreen(e,&hidden);
    IUIAutomationElement_Release(e);
    return SUCCEEDED(hr)&&!hidden;
}
static enum BgResult menuLock(IUIAutomation *u,HWND main,LONG id){
    static const WCHAR *const more[]={L"更多",L"更多选项",L"设置及其他",L"更多功能",L"More",L"Settings and More",NULL};
    static const WCHAR *const lock[]={L"锁定",L"锁定微信",L"Lock",L"Lock WeChat",NULL};
    Element *root=NULL;
    DWORD pid=0;GetWindowThreadProcessId(main,&pid);
    if(!pid||!current(id)||FAILED(IUIAutomation_ElementFromHandle(u,main,&root))||!root)return UNAVAILABLE;
    enum BgResult result=UNAVAILABLE;
    if(verifyPage(u,root)){result=CONFIRMED;goto done;}
    if(!current(id))goto done;
    Element *button=byName(u,root,UIA_ButtonControlTypeId,more);
    if(!button)goto done;
    bool opened=invokeControl(button,pid,main,id,true);
    IUIAutomationElement_Release(button);
    if(!opened)goto done;
    result=MENU_OPENED;
    for(int round=0;round<3&&current(id)&&result!=INVOKED;round++){
        Sleep(130);
        Popups p={.pid=pid,.main=main};
        EnumWindows(popups,(LPARAM)&p);
        for(int i=0;i<=p.count&&current(id);i++){
            Element *menu=NULL;
            if(i==p.count)menu=root;
            else if(FAILED(IUIAutomation_ElementFromHandle(u,p.items[i],&menu))||!menu)continue;
            Element *entry=byName(u,menu,UIA_MenuItemControlTypeId,lock);
            if(i!=p.count)IUIAutomationElement_Release(menu);
            if(!entry)continue;
            bool ok=invokeControl(entry,pid,main,id,false);
            IUIAutomationElement_Release(entry);
            if(ok){result=INVOKED;break;}
        }
    }
    if(result==INVOKED&&current(id)){
        Sleep(450);
        if(current(id)&&verifyPage(u,root))result=CONFIRMED;
    }
done:
    IUIAutomationElement_Release(root);
    return result;
}
static BOOL CALLBACK includeHidden(HWND h,LPARAM arg){
    if(!mainWindow(h))return TRUE;
    Search *s=(Search*)arg;
    if(s->first){
        RECT a,b; GetWindowRect(s->first,&a); GetWindowRect(h,&b);
        LONG sa=(a.right-a.left)*(a.bottom-a.top),sb=(b.right-b.left)*(b.bottom-b.top);
        bool ha=IsWindowVisible(s->first),hb=IsWindowVisible(h);
        if((hb&&!ha)||(hb==ha&&sb>sa))s->first=h;
        s->many=true;
    }else s->first=h;
    return TRUE;
}
static DWORD WINAPI background(void *data){
    LONG id=(LONG)(INT_PTR)data;
    enum BgResult result=UNAVAILABLE;
    Search s={0}; EnumWindows(includeHidden,(LPARAM)&s);
    if(!s.first&&!running())result=NOT_RUNNING;
    else if(s.first&&current(id)&&SUCCEEDED(CoInitializeEx(NULL,COINIT_MULTITHREADED))){
        IUIAutomation *u=NULL;
        if(SUCCEEDED(CoCreateInstance(&CLSID_CUIAutomation,NULL,CLSCTX_INPROC_SERVER,&IID_IUIAutomation,(void**)&u))&&u){
            result=menuLock(u,s.first,id);
            IUIAutomation_Release(u);
        }
        CoUninitialize();
    }
    InterlockedExchange(&workerLive,0);
    PostMessageW(win,BG_DONE,(WPARAM)result,(LPARAM)id);
    return 0;
}
static void launchBackground(LONG id){
    if(InterlockedCompareExchange(&workerLive,1,0)!=0)return;
    HANDLE thread=CreateThread(NULL,0,background,(void*)(INT_PTR)id,0,NULL);
    if(thread)CloseHandle(thread);
    else InterlockedExchange(&workerLive,0);
}
