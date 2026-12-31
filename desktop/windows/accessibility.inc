// SPDX-License-Identifier: BSD-3-Clause
    // Keep the system provider for native HWNDs. Expose the keyboard order and
    // geometry of the Direct2D surface as MSAA simple children on demand.
    struct Accessible final:IAccessible {
        std::atomic<ULONG> refs{1};
        ComPtr<IAccessible> system;
        HWND hwnd;
        Window* owner;
        LONG nativeCount=0;
        unsigned revision;
        ui::Page page;
        vector<int> ids;
        explicit Accessible(Window& w):hwnd(w.hwnd),owner(&w),revision(w.peerRevision),page(w.page){
            for(auto& a:w.hits)ids.push_back(a.id);
        }
        bool live()const{
            return reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA))==owner&&owner->page==page;
        }
        const Area* item(VARIANT v)const{
            if(v.vt!=VT_I4||v.lVal<=nativeCount||!live())return nullptr;
            auto index=size_t(v.lVal-nativeCount-1);
            if(index>=ids.size()||index>=owner->hits.size())return nullptr;
            auto& a=owner->hits[index];
            if(a.id!=ids[index]||(a.id>=firstId&&revision!=owner->peerRevision))return nullptr;
            return &a;
        }
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,void** out)override{
            if(!out)return E_POINTER;
            *out=nullptr;
            if(iid!=IID_IUnknown&&iid!=IID_IDispatch&&iid!=IID_IAccessible)return E_NOINTERFACE;
            *out=static_cast<IAccessible*>(this);AddRef();return S_OK;
        }
        ULONG STDMETHODCALLTYPE AddRef()override{return ++refs;}
        ULONG STDMETHODCALLTYPE Release()override{ULONG n=--refs;if(!n)delete this;return n;}
        HRESULT STDMETHODCALLTYPE GetTypeInfoCount(UINT* n)override{if(!n)return E_POINTER;*n=0;return S_OK;}
        HRESULT STDMETHODCALLTYPE GetTypeInfo(UINT,LCID,ITypeInfo**)override{return E_NOTIMPL;}
        HRESULT STDMETHODCALLTYPE GetIDsOfNames(REFIID,LPOLESTR*,UINT,LCID,DISPID*)override{return E_NOTIMPL;}
        HRESULT STDMETHODCALLTYPE Invoke(DISPID,REFIID,LCID,WORD,DISPPARAMS*,VARIANT*,EXCEPINFO*,UINT*)override{return E_NOTIMPL;}
        HRESULT STDMETHODCALLTYPE get_accParent(IDispatch** p)override{return system->get_accParent(p);}
        HRESULT STDMETHODCALLTYPE get_accChildCount(LONG* n)override{
            if(!n)return E_POINTER;
            *n=nativeCount+(live()?LONG(ids.size()):0);return S_OK;
        }
        HRESULT STDMETHODCALLTYPE get_accChild(VARIANT v,IDispatch** p)override{
            if(!p)return E_POINTER;
            *p=nullptr;return item(v)?S_FALSE:system->get_accChild(v,p);
        }
        HRESULT STDMETHODCALLTYPE get_accName(VARIANT v,BSTR* out)override{
            if(!out)return E_POINTER;
            auto a=item(v);if(!a)return system->get_accName(v,out);
            if(a->id>=firstId){
                auto d=owner->model.device(a->id-firstId);
                if(!d)return E_FAIL;
                try{
                    auto label=d->fullLabel();
                    *out=SysAllocString(label.c_str());
                }catch(...){return E_OUTOFMEMORY;}
            }else *out=SysAllocString(a->label.c_str());
            return *out?S_OK:E_OUTOFMEMORY;
        }
        HRESULT STDMETHODCALLTYPE get_accRole(VARIANT v,VARIANT* out)override{
            if(!out)return E_POINTER;
            auto a=item(v);if(!a)return system->get_accRole(v,out);
            out->vt=VT_I4;out->lVal=a->role;return S_OK;
        }
        HRESULT STDMETHODCALLTYPE get_accState(VARIANT v,VARIANT* out)override{
            if(!out)return E_POINTER;
            auto a=item(v);if(!a)return system->get_accState(v,out);
            out->vt=VT_I4;out->lVal=STATE_SYSTEM_FOCUSABLE;
            if(a->checked)out->lVal|=STATE_SYSTEM_CHECKED;
            if(!IsWindowEnabled(hwnd))out->lVal|=STATE_SYSTEM_UNAVAILABLE;
            if(GetFocus()==hwnd&&owner->focus==a->id)out->lVal|=STATE_SYSTEM_FOCUSED;
            if(!IsWindowVisible(hwnd)||a->r.bottom<=owner->scroll||a->r.top>=owner->scroll+owner->viewport)
                out->lVal|=STATE_SYSTEM_OFFSCREEN;
            return S_OK;
        }
        HRESULT child(int id,VARIANT* out)const{
            auto i=std::find(ids.begin(),ids.end(),id);
            if(i==ids.end())return S_FALSE;
            VARIANT v{};v.vt=VT_I4;v.lVal=nativeCount+1+LONG(i-ids.begin());
            if(!item(v))return S_FALSE;
            *out=v;return S_OK;
        }
        HRESULT STDMETHODCALLTYPE get_accFocus(VARIANT* out)override{
            if(!out)return E_POINTER;
            if(live()&&GetFocus()==hwnd&&child(owner->focus,out)==S_OK)return S_OK;
            return system->get_accFocus(out);
        }
        HRESULT STDMETHODCALLTYPE accLocation(LONG* x,LONG* y,LONG* w,LONG* h,VARIANT v)override{
            if(!x||!y||!w||!h)return E_POINTER;
            auto a=item(v);if(!a)return system->accLocation(x,y,w,h,v);
            auto px=[&](float p){return LONG(std::round(p*owner->dpi/96));};
            POINT p{px(owner->origin+a->r.left),px(owner->bar-owner->scroll+a->r.top)};
            ClientToScreen(hwnd,&p);*x=p.x;*y=p.y;*w=px(a->r.right-a->r.left);*h=px(a->r.bottom-a->r.top);return S_OK;
        }
        HRESULT STDMETHODCALLTYPE accHitTest(LONG x,LONG y,VARIANT* out)override{
            if(!out)return E_POINTER;
            POINT p{x,y};ScreenToClient(hwnd,&p);
            if(live()&&child(owner->hit(p.x,p.y),out)==S_OK)return S_OK;
            return system->accHitTest(x,y,out);
        }
        HRESULT STDMETHODCALLTYPE accSelect(LONG flags,VARIANT v)override{
            auto a=item(v);if(!a)return system->accSelect(flags,v);
            if(flags!=SELFLAG_TAKEFOCUS||!IsWindowEnabled(hwnd))return E_INVALIDARG;
            auto r=a->r;owner->focus=a->id;SetFocus(hwnd);
            if(!live())return E_FAIL;
            owner->ensureVisible(r.top-6,r.bottom+6);InvalidateRect(hwnd,nullptr,FALSE);return S_OK;
        }
        HRESULT STDMETHODCALLTYPE get_accDefaultAction(VARIANT v,BSTR* out)override{
            if(!out)return E_POINTER;
            if(!item(v))return system->get_accDefaultAction(v,out);
            *out=SysAllocString(tr(L"激活",L"Activate"));return *out?S_OK:E_OUTOFMEMORY;
        }
        HRESULT STDMETHODCALLTYPE accDoDefaultAction(VARIANT v)override{
            if(v.vt!=VT_I4||v.lVal<=nativeCount)return system->accDoDefaultAction(v);
            auto a=item(v);
            if(!a||!IsWindowVisible(hwnd)||!IsWindowEnabled(hwnd)||owner->networkMenu||(owner->editing&&a->id!=recordId))return E_FAIL;
            owner->action(a->id);return S_OK;
        }
        HRESULT STDMETHODCALLTYPE get_accSelection(VARIANT* p)override{return system->get_accSelection(p);}
        HRESULT STDMETHODCALLTYPE get_accValue(VARIANT v,BSTR* p)override{return system->get_accValue(v,p);}
        HRESULT STDMETHODCALLTYPE get_accDescription(VARIANT v,BSTR* p)override{return system->get_accDescription(v,p);}
        HRESULT STDMETHODCALLTYPE get_accHelp(VARIANT v,BSTR* p)override{return system->get_accHelp(v,p);}
        HRESULT STDMETHODCALLTYPE get_accHelpTopic(BSTR* p,VARIANT v,LONG* i)override{return system->get_accHelpTopic(p,v,i);}
        HRESULT STDMETHODCALLTYPE get_accKeyboardShortcut(VARIANT v,BSTR* p)override{return system->get_accKeyboardShortcut(v,p);}
        HRESULT STDMETHODCALLTYPE accNavigate(LONG dir,VARIANT v,VARIANT* p)override{return system->accNavigate(dir,v,p);}
        HRESULT STDMETHODCALLTYPE put_accName(VARIANT,BSTR)override{return E_NOTIMPL;}
        HRESULT STDMETHODCALLTYPE put_accValue(VARIANT,BSTR)override{return E_NOTIMPL;}
    };
    int announced=0;
    bool announcedChecked=false;
    void announceFocus(){
        if(GetFocus()!=hwnd||!focus){announced=0;return;}
        const auto it=std::find_if(hits.begin(),hits.end(),[&](auto& a){return a.id==focus;});
        if(it==hits.end()){announced=0;return;}
        if(announced==focus&&announcedChecked==it->checked)return;
        DWORD event=announced==focus?EVENT_OBJECT_STATECHANGE:EVENT_OBJECT_FOCUS;
        announced=focus;announcedChecked=it->checked;
        if(!IsWinEventHookInstalled(event))return;
        const auto index=LONG(it-hits.begin())+1;
        auto client=accessible();
        if(client)NotifyWinEvent(event,hwnd,OBJID_CLIENT,client->nativeCount+index);
    }
    ComPtr<Accessible> accessible(){
        ComPtr<Accessible> result;
        result.Attach(new Accessible(*this));
        if(FAILED(CreateStdAccessibleObject(hwnd,OBJID_CLIENT,IID_IAccessible,reinterpret_cast<void**>(result->system.GetAddressOf())))||
           FAILED(result->system->get_accChildCount(&result->nativeCount)))return {};
        return result;
    }
