// SPDX-License-Identifier: BSD-3-Clause
// Native GTK forms over the common asynchronous desktop Taildrive client.
struct DrivePane:std::enable_shared_from_this<DrivePane> {
    GtkWidget *root{},*body{},*entry{},*localList{},*formRow{},*addButton{},*copyAddress{};
    bool editing=false;
    int renameIndex=-1;
    Core* core{};vector<GtkWidget*> adaptiveRows;bool compact=false,stackActions=false;
    bool homeFrame=false,onlyGuide=false,unavailableFrame=false;guint recheck=0;
    string issue;
    bool stable()const{return homeFrame||onlyGuide||unavailableFrame;}
    GCancellable *cancel=g_cancellable_new();
    bool closed=false,pending=false,formFlow=false;
#ifdef TN_DRIVE_FIXTURE
    struct Fixture {bool known=true,share=true,access=true;vector<DriveShare> rows;};
    std::shared_ptr<Fixture> mock;
#endif
    bool nativeWorking=false;DriveSnapshot current;
    std::shared_ptr<std::atomic_bool> closedToken=std::make_shared<std::atomic_bool>(false);
    enum class NativeForm { None, Pick, Add, Rename, Stop, Error };
    NativeForm nativeForm=NativeForm::None;
    size_t selected=0;
    struct FolderStamp {
        string chosen,path;dev_t device{};ino_t inode{};
        static FolderStamp read(const string& chosen){
            auto* raw=realpath(chosen.c_str(),nullptr);
            require(raw,tr("请选择本机文件夹。","Choose a local folder."));
            string path(raw);free(raw);struct stat st{};
            require(validUtf8(path)&&stat(path.c_str(),&st)==0&&S_ISDIR(st.st_mode),
                tr("请选择本机文件夹。","Choose a local folder."));
            return {chosen,path,st.st_dev,st.st_ino};
        }
        void verify()const{
            auto now=read(chosen);
            require(now.path==path&&now.device==device&&now.inode==inode,
                tr("文件夹已变更，请重新选择。","Folder changed. Choose it again."));
        }
    };
    std::optional<FolderStamp> folder;
#ifdef TN_DRIVE_FIXTURE
    static DriveClient fixtureClient(std::shared_ptr<Fixture> mock,std::optional<DriveMutation> mutation){
        return DriveClient([mock,mutation](string_view method,string_view path,string_view body,unsigned expected,string_view scope,string_view session,string_view precondition){
            if(path=="/localapi/v0/tailnova-status?peers=false"&&method=="GET"){
                // Give the real asynchronous form a chance to display loading.
                std::this_thread::sleep_for(std::chrono::milliseconds(60));
                string status=R"({"TailNovaProtocol":1,"TailNovaSession":"0123456789abcdef0123456789abcdef","BackendState":"Running","Self":{"ID":"fixture","UserID":42,"Online":true,"TailscaleIPs":["100.64.0.1"])";
                if(mock->known){
                    status+=",\"CapMap\":{";
                    if(mock->share)status+="\"drive:share\":[]";
                    if(mock->share&&mock->access)status+=",";
                    if(mock->access)status+="\"drive:access\":[]";
                    status+="}";
                }
                return status+"}}";
            }
            require(path==driveSharesPath&&scope=="42:fixture"&&session=="0123456789abcdef0123456789abcdef");
            if(method=="GET"){
                require(expected==200&&precondition.empty());
                string out="[";
                for(const auto& row:mock->rows){
                    if(out.size()>1)out+=",";
                    out+="{\"name\":"+driveJsonString(row.name)+",\"path\":"+driveJsonString(row.path)+",\"who\":"+driveJsonString(row.who)+"}";
                }
                return out+"]";
            }
            require(mutation.has_value());
            const auto& m=*mutation;
            require(precondition==(m.action==DriveAction::Add?"absent":m.expected));
            auto row=std::find_if(mock->rows.begin(),mock->rows.end(),[&](const auto& r){return r.name==m.old;});
            if(method=="PUT"){
                require(expected==201&&body=="{\"name\":"+driveJsonString(m.name)+",\"path\":"+driveJsonString(m.path)+"}");
                mock->rows.push_back({m.name,m.path,"user"});
            }else if(method=="POST"){
                require(expected==204&&row!=mock->rows.end()&&body=="["+driveJsonString(m.old)+","+driveJsonString(m.name)+"]");
                row->name=m.name;
            }else{
                require(method=="DELETE"&&expected==204&&row!=mock->rows.end()&&body==m.old);
                mock->rows.erase(row);
            }
            return string{};
        });
    }
#endif
    void nativeError(const string& message){
        nativeForm=NativeForm::Error;folder.reset();
        if(!homeFrame||!localList){problem(message.c_str());return;}
        pending=true;formFlow=true;cancelRetry();
        auto* form=inlineForm();label(form,message.c_str(),"tn-dot-error");
        auto* actions=GTK_BOX(gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6));
        gtk_widget_set_halign(GTK_WIDGET(actions),GTK_ALIGN_END);gtk_box_append(form,GTK_WIDGET(actions));
        gtk_widget_grab_focus(small(actions,tr("返回","Back"),"ok"));
    }
    void nativeWork(std::optional<DriveMutation> mutation={},string chosen={}){
        if(nativeWorking||closed)return;
        nativeWorking=true;pending=false;
        if(!mutation&&chosen.empty()&&homeFrame)gtk_widget_add_css_class(localList,"tn-refreshing");
        if(chosen.empty())enableActions(body,false);
        if(!stable())loading(ui::share::checking.get());
        auto keep=shared_from_this();auto scope=current.scope;auto session=current.session;auto stamp=folder;
        struct Completion {std::shared_ptr<DrivePane> pane;DriveSnapshot result;string error;bool form;std::optional<FolderStamp> picked;};
        auto* done=new Completion{keep,{},{},mutation.has_value()||!chosen.empty(),{}};
        auto client=DriveClient();auto alive=closedToken;
#ifdef TN_DRIVE_FIXTURE
        if(mock)client=fixtureClient(mock,mutation);
#endif
        try{
            std::thread([done,scope,session,chosen=std::move(chosen),mutation=std::move(mutation),stamp=std::move(stamp),client=std::move(client),alive=std::move(alive)]{
                try{
                    if(!chosen.empty())done->picked=FolderStamp::read(chosen);
                    else if(mutation){
                        done->result=client.mutate(scope,session,*mutation,[&]{
                            require(!alive->load());
                            if(mutation->action==DriveAction::Add){require(stamp.has_value());stamp->verify();}
                        });
                    }else done->result=client.snapshot();
                }catch(const Error& e){done->error=e.hasMessage()?e.why:tr("无法访问 Taildrive，请检查服务及权限。","Cannot access Taildrive. Check the service and permissions.");}
                catch(...){done->error=tr("无法访问 Taildrive，请检查服务及权限。","Cannot access Taildrive. Check the service and permissions.");}
                g_idle_add_full(G_PRIORITY_DEFAULT,+[](gpointer data)->gboolean{
                    auto* done=static_cast<Completion*>(data);auto p=done->pane;
                    p->nativeWorking=false;
                    if(!p->closed&&p->localList)gtk_widget_remove_css_class(p->localList,"tn-refreshing");
                    if(p->closed||(!p->visible()&&!done->form))return G_SOURCE_REMOVE;
                    if(!done->error.empty()){
                        if(done->form)p->nativeError(done->error);
                        else p->problem(done->error.c_str());
                        return G_SOURCE_REMOVE;
                    }
                    if(done->picked){
                        p->pending=true;p->folder=std::move(done->picked);p->nativeForm=NativeForm::Add;
                        p->editForm(true,p->folder->path,{});
                    }else p->showSnapshot(std::move(done->result));
                    return G_SOURCE_REMOVE;
                },done,+[](gpointer data){delete static_cast<Completion*>(data);});
            }).detach();
        }catch(...){delete done;nativeWorking=false;problem(tr("无法读取共享页面。","Cannot read sharing page."));}
    }
    void send(const char* value){
        if(closed||!pending||nativeWorking)return;
        try{
            if(!value){
                nativeForm=NativeForm::None;folder.reset();closeForm();
                enableActions(body,true);stableFrame();return;
            }
            string action(value);
            if(nativeForm==NativeForm::Error){
                nativeForm=NativeForm::None;folder.reset();closeForm();formFlow=false;nativeWork();return;
            }
            if(nativeForm==NativeForm::Pick){
                require(!action.empty());nativeWork({},std::move(action));return;
            }
            if(nativeForm==NativeForm::Add||nativeForm==NativeForm::Rename){
                require(validShareName(action),tr("名称格式无效。","Invalid share name."));
                DriveMutation m{nativeForm==NativeForm::Add?DriveAction::Add:DriveAction::Rename,{},action,{},{}};
                if(nativeForm==NativeForm::Add){require(folder.has_value());m.path=folder->path;}
                else{
                    const auto& row=current.shares.at(selected);
                    if(row.name==action){send(nullptr);return;}
                    m.old=row.name;m.expected=driveShareKey(row);
                }
                nativeWork(std::move(m));return;
            }
            if(action=="refresh"&&nativeForm==NativeForm::None){nativeWork();return;}
            if(action=="add"&&current.share){
                formFlow=true;cancelRetry();nativeForm=NativeForm::Pick;editActions(true);
                chooseDirectory(tr("选择要共享的文件夹","Choose a directory to share"));return;
            }
            const auto colon=action.find(':');
            if(colon==string::npos||!current.share)return;
            auto which=action.substr(0,colon),suffix=action.substr(colon+1);
            size_t index=0;
            auto parse=std::from_chars(suffix.data(),suffix.data()+suffix.size(),index);
            require(parse.ec==std::errc{}&&parse.ptr==suffix.data()+suffix.size()&&index<current.shares.size());
            const auto& row=current.shares[index];
            if(which=="rename"){
                selected=index;formFlow=true;cancelRetry();editActions(true);nativeForm=NativeForm::Rename;
                editForm(false,row.path,row.name);return;
            }
            if(which=="stop"&&formFlow&&nativeForm==NativeForm::Stop&&selected==index)
                nativeWork(DriveMutation{DriveAction::Stop,row.name,{},{},driveShareKey(row)});
        }catch(const Error& e){nativeError(e.hasMessage()?e.why:tr("操作未完成。","Operation did not complete."));}
        catch(...){nativeError(tr("操作未完成。","Operation did not complete."));}
    }
    ~DrivePane(){g_clear_object(&cancel);}
    void cancelRetry(){if(recheck){g_source_remove(recheck);recheck=0;}}
    // A cached stable frame may remain visible while a new snapshot is read or
    // rechecks permissions. Disable its actions (not the folder text) until
    // the client has supplied a new workspace; never replay a stale row index.
    static void enableActions(GtkWidget* widget,bool enabled){
        if(GTK_IS_BUTTON(widget)||GTK_IS_MENU_BUTTON(widget)||GTK_IS_ENTRY(widget)){
            gtk_widget_set_sensitive(widget,enabled);return;
        }
        for(auto child=gtk_widget_get_first_child(widget);child;child=gtk_widget_get_next_sibling(child))enableActions(child,enabled);
    }
    void suspend(){pending=false;if(body&&!closed)enableActions(body,false);}
    void stop(){closed=true;closedToken->store(true);cancelRetry();g_cancellable_cancel(cancel);suspend();}
    bool visible()const{
        if(!gtk_widget_get_mapped(root))return false;
        auto* top=gtk_widget_get_root(root);
        auto* surface=GTK_IS_NATIVE(top)?gtk_native_get_surface(GTK_NATIVE(top)):nullptr;
        return !surface||!GDK_IS_TOPLEVEL(surface)||!(gdk_toplevel_get_state(GDK_TOPLEVEL(surface))&GDK_TOPLEVEL_STATE_MINIMIZED);
    }
    void windowHidden(){hidden();} // preserve an in-progress edit/write, never interrupt it on minimize
    void armRetry(){
        if(recheck||closed||!visible()||(!onlyGuide&&!unavailableFrame))return;
        auto top=gtk_widget_get_root(root);
        if(!GTK_IS_WINDOW(top)||!gtk_window_is_active(GTK_WINDOW(top)))return;
        recheck=g_timeout_add_seconds(60,+[](gpointer data)->gboolean{
            auto s=static_cast<DrivePane*>(data);
            if(s->closed||!s->visible()||(!s->onlyGuide&&!s->unavailableFrame)){
                s->recheck=0;return G_SOURCE_REMOVE;
            }
            auto window=gtk_widget_get_root(s->root);
            if(!GTK_IS_WINDOW(window)||!gtk_window_is_active(GTK_WINDOW(window))){
                s->recheck=0;
                return G_SOURCE_REMOVE;
            }
            s->refresh();
            return G_SOURCE_CONTINUE;
        },this);
    }
    void editActions(bool active){
        editing=active;
        if(addButton){
            const bool hide=active&&renameIndex<1;
            // Reserve the native button's width and height while editing; do
            // not expose an invisible duplicate action to keyboard or AT.
            gtk_widget_set_opacity(addButton,hide?0:1);
            gtk_widget_set_can_target(addButton,!hide);
            gtk_widget_set_focusable(addButton,!hide);
            gtk_accessible_update_state(GTK_ACCESSIBLE(addButton),GTK_ACCESSIBLE_STATE_HIDDEN,hide,-1);
        }
        // WebDAV uses the already displayed fixed address, does not consult the service, so copying it cannot change the in-progress publication.
        if(active&&copyAddress)gtk_widget_set_sensitive(copyAddress,TRUE);
    }
    void stableFrame(){
        formFlow=false;renameIndex=-1;editActions(false);
        if(!visible()){cancelRetry();suspend();return;}
        if(onlyGuide||unavailableFrame)armRetry();else cancelRetry();
    }
    void hidden(){
        cancelRetry();
        // A pending confirmation or text-entry form belongs to the current
        // workspace and survives a tab change. An idle/read-only snapshot does not.
        if(!formFlow)suspend();
    }
    static GtkWidget* label(GtkBox* b,const char* s,const char* style=nullptr){
        auto w=gtk_label_new(s);gtk_label_set_xalign(GTK_LABEL(w),0);gtk_label_set_wrap(GTK_LABEL(w),TRUE);gtk_label_set_wrap_mode(GTK_LABEL(w),PANGO_WRAP_WORD_CHAR);
        if(style)gtk_widget_add_css_class(w,style);
        gtk_box_append(b,w);return w;
    }
    void clear(){adaptiveRows.clear();entry=localList=formRow=addButton=copyAddress=nullptr;while(auto w=gtk_widget_get_first_child(body))gtk_box_remove(GTK_BOX(body),w);}
    void loading(const char* message){
        homeFrame=onlyGuide=unavailableFrame=false;clear();
        label(GTK_BOX(body),message,"dim-label");
    }
    void unavailable(const char* message){
        current={};
        if(unavailableFrame&&issue==message&&gtk_widget_get_first_child(body))return;
        issue=message;loading(issue.c_str());unavailableFrame=true;
        auto b=gtk_button_new_with_label(tr("重试","Try again"));gtk_widget_set_halign(b,GTK_ALIGN_START);
        gtk_box_append(GTK_BOX(body),b);g_signal_connect_swapped(b,"clicked",G_CALLBACK(+[](DrivePane* p){p->refresh();}),this);
    }
    void problem(const char* message){
        if(closed)return;
        suspend();unavailable(message);stableFrame();
        if(visible())enableActions(body,true); // retry is local
    }
    // Global refresh updates an already-open sharing workspace without losing
    // an in-progress rename or confirmation form.
    void refresh(){
        if(!closed&&visible()&&!formFlow&&!nativeWorking)nativeWork();
    }
    GtkWidget* small(GtkBox* box,const char* caption,const char* reply){
        auto* b=gtk_button_new_with_label(caption);
        g_object_set_data_full(G_OBJECT(b),"tn-answer",g_strdup(reply),g_free);
        g_signal_connect(b,"clicked",G_CALLBACK(+[](GtkButton* w,gpointer data){
            auto* p=static_cast<DrivePane*>(data);auto* val=static_cast<const char*>(g_object_get_data(G_OBJECT(w),"tn-answer"));
            if(!gtk_widget_is_sensitive(GTK_WIDGET(w)))return;
            if(g_str_has_prefix(val,"stop:")){
                auto* row=gtk_widget_get_ancestor(GTK_WIDGET(w),GTK_TYPE_LIST_BOX_ROW);
                p->confirmStop(gtk_list_box_row_get_index(GTK_LIST_BOX_ROW(row)),val);
            }else if(!strcmp(val,"!back")){
                p->cancelStop();
            }else if(g_str_has_prefix(val,"!stop:")){
                string action=val+1;p->send(action.c_str());
            }else if(!strcmp(val,"!entry")){
                if(p->entry) {string answer=gtk_editable_get_text(GTK_EDITABLE(p->entry));p->send(answer.c_str());}
            }else{
                if(g_str_has_prefix(val,"rename:"))
                    p->renameIndex=gtk_list_box_row_get_index(GTK_LIST_BOX_ROW(gtk_widget_get_ancestor(GTK_WIDGET(w),GTK_TYPE_LIST_BOX_ROW)));
                string answer=val;p->send(answer=="!cancel"?nullptr:answer.c_str());
            }
        }),this);
        gtk_box_append(box,b);return b;
    }
    static void inset(GtkWidget* w,int x,int y){
        gtk_widget_set_margin_start(w,x);gtk_widget_set_margin_end(w,x);
        gtk_widget_set_margin_top(w,y);gtk_widget_set_margin_bottom(w,y);
    }
    void setCompact(bool small,bool tiny){
        stackActions=tiny;
        compact=small;
        for(auto row:adaptiveRows){
            bool column=gtk_widget_has_css_class(row,"tn-share-actions")?tiny:small;
            gtk_orientable_set_orientation(GTK_ORIENTABLE(row),column?GTK_ORIENTATION_VERTICAL:GTK_ORIENTATION_HORIZONTAL);
        }
    }
    GtkBox* adaptive(GtkBox* parent,int spacing){
        auto* box=gtk_box_new(compact?GTK_ORIENTATION_VERTICAL:GTK_ORIENTATION_HORIZONTAL,spacing);
        gtk_box_append(parent,box);adaptiveRows.push_back(box);return GTK_BOX(box);
    }
    GtkBox* listRow(int vertical=10){
        auto* row=gtk_list_box_row_new();gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row),FALSE);
        auto* box=gtk_box_new(GTK_ORIENTATION_VERTICAL,6);inset(box,12,vertical);
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row),box);gtk_list_box_append(GTK_LIST_BOX(localList),row);
        return GTK_BOX(box);
    }
    GtkBox* folderIdentity(GtkBox* line){
        auto* identity=GTK_BOX(gtk_box_new(GTK_ORIENTATION_HORIZONTAL,10));
        gtk_widget_set_hexpand(GTK_WIDGET(identity),TRUE);gtk_box_append(line,GTK_WIDGET(identity));
        auto* ico=makeIcon(ui::Icon::Folder);
        gtk_widget_add_css_class(ico,"tn-folder");gtk_widget_set_valign(ico,GTK_ALIGN_CENTER);gtk_box_append(identity,ico);
        auto* words=gtk_box_new(GTK_ORIENTATION_VERTICAL,0);
        gtk_widget_set_hexpand(words,TRUE);gtk_box_append(identity,words);
        return GTK_BOX(words);
    }
    static void singleLine(GtkWidget* w,PangoEllipsizeMode mode){
        gtk_label_set_wrap(GTK_LABEL(w),FALSE);
        gtk_label_set_ellipsize(GTK_LABEL(w),mode);
        gtk_label_set_selectable(GTK_LABEL(w),TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(w),1);
    }
    GtkBox* folderActions(GtkBox* line,GtkAlign align=GTK_ALIGN_CENTER){
        auto* actions=adaptive(line,6);
        gtk_widget_add_css_class(GTK_WIDGET(actions),"tn-share-actions");
        gtk_orientable_set_orientation(GTK_ORIENTABLE(actions),stackActions?GTK_ORIENTATION_VERTICAL:GTK_ORIENTATION_HORIZONTAL);
        gtk_widget_set_valign(GTK_WIDGET(actions),align);
        gtk_widget_set_halign(GTK_WIDGET(actions),GTK_ALIGN_END);
        return actions;
    }
    GtkBox* folderLine(GtkBox* parent,size_t i){
        auto* line=adaptive(parent,6);
        auto* words=folderIdentity(line);
        const auto& share=current.shares[i];
        singleLine(label(words,share.name.c_str(),"tn-folder-name"),PANGO_ELLIPSIZE_END);
        singleLine(label(words,share.path.c_str(),"tn-folder-path"),PANGO_ELLIPSIZE_MIDDLE);
        return folderActions(line);
    }
    void folderRow(size_t i){
        auto* actions=folderLine(listRow(7),i);
        const auto& share=current.shares[i];
        const auto idx=std::to_string(i);
        auto* rename=small(actions,ui::share::rename.get(),("rename:"+idx).c_str());
        auto* stop=small(actions,ui::share::stop.get(),("stop:"+idx).c_str());
        gtk_widget_add_css_class(stop,"tn-stop");
        gtk_widget_add_css_class(rename,"tn-rename");
        gtk_accessible_update_property(GTK_ACCESSIBLE(stop),GTK_ACCESSIBLE_PROPERTY_DESCRIPTION,ui::share::stopHint.get(),-1);
        for(auto* b:{rename,stop}){
            auto desc=string(gtk_button_get_label(GTK_BUTTON(b)))+" · "+share.name;
            gtk_accessible_update_property(GTK_ACCESSIBLE(b),GTK_ACCESSIBLE_PROPERTY_LABEL,desc.c_str(),-1);
        }
    }
    void home(){
        clear();homeFrame=true;onlyGuide=unavailableFrame=false;
        localList=gtk_list_box_new();gtk_widget_add_css_class(localList,"boxed-list");gtk_widget_add_css_class(localList,"tn-section-card");gtk_widget_add_css_class(localList,"tn-share-list");
        gtk_list_box_set_selection_mode(GTK_LIST_BOX(localList),GTK_SELECTION_NONE);gtk_box_append(GTK_BOX(body),localList);
        if(current.access){
            auto* row=listRow();
            auto* connection=gtk_widget_get_parent(GTK_WIDGET(row));
            gtk_widget_add_css_class(connection,"tn-connection");
            if(current.share)gtk_widget_set_margin_bottom(connection,8);
            auto* slot=adaptive(row,6);
            auto* details=GTK_BOX(gtk_box_new(GTK_ORIENTATION_VERTICAL,4));gtk_box_append(slot,GTK_WIDGET(details));
            gtk_widget_set_hexpand(GTK_WIDGET(details),TRUE);
            auto* title=GTK_BOX(gtk_box_new(GTK_ORIENTATION_HORIZONTAL,10));gtk_box_append(details,GTK_WIDGET(title));
            label(title,ui::share::webdavLabel.get(),"heading");
            label(title,(string("●  ")+ui::share::accessEnabled.get()).c_str(),"tn-access");
            auto* address=label(details,ui::share::webdavAddress,"tn-address-slot");
            gtk_label_set_selectable(GTK_LABEL(address),TRUE);
            gtk_label_set_max_width_chars(GTK_LABEL(address),1);
            gtk_widget_set_hexpand(address,TRUE);
            gtk_widget_set_direction(address,GTK_TEXT_DIR_LTR);
            auto* copy=copyAddress=gtk_button_new_with_label(ui::share::copyWebdav.get());
            buttonIcon(copy,ui::Icon::Copy);gtk_widget_set_valign(copy,GTK_ALIGN_CENTER);gtk_widget_set_halign(copy,GTK_ALIGN_END);
            gtk_widget_add_css_class(copy,"tn-action");gtk_box_append(slot,copy);
            g_signal_connect(copy,"clicked",G_CALLBACK(+[](GtkWidget* button,gpointer data){
                auto* pane=static_cast<DrivePane*>(data);
                gdk_clipboard_set_text(gtk_widget_get_clipboard(button),ui::share::webdavAddress);
                pane->core->toast(ui::share::webdavCopied.get());
            }),this);
        }
        if(current.share){
            auto* head=listRow(0);
            inset(GTK_WIDGET(head),0,0);
            gtk_widget_add_css_class(gtk_widget_get_parent(GTK_WIDGET(head)),"tn-share-head");
            auto* bar=GTK_BOX(gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6));gtk_box_append(head,GTK_WIDGET(bar));
            gtk_widget_set_halign(GTK_WIDGET(bar),GTK_ALIGN_END);
            auto* add=addButton=small(bar,ui::share::add.get(),"add");gtk_widget_add_css_class(add,"tn-primary");gtk_widget_set_valign(add,GTK_ALIGN_CENTER);
            buttonIcon(add,ui::Icon::Add);gtk_widget_set_halign(add,GTK_ALIGN_END);
            if(!current.shares.empty()){
                for(size_t i=0;i<current.shares.size();++i)folderRow(i);
            }else{
                auto* empty=listRow(14);
                if(current.note.empty()){
                    label(empty,ui::share::noFolders.get(),"heading");label(empty,ui::share::emptyHint.get(),"dim-label");
                }else label(empty,current.note.c_str(),"dim-label");
            }
            gtk_widget_add_css_class(gtk_widget_get_last_child(localList),"tn-last-folder");
        }
    }
    void guide(){
        if(onlyGuide&&gtk_widget_get_first_child(body))return;
        clear();homeFrame=unavailableFrame=false;onlyGuide=true;
        label(GTK_BOX(body),ui::share::setupNote.get());
        address();policyCode();
    }
    void address(){
        auto link=GTK_LABEL(label(GTK_BOX(body),""));
        auto markup=g_markup_printf_escaped("<a href=\"%s\">%s</a>",ui::share::policyUrl,ui::share::policyUrl);
        gtk_label_set_markup(link,markup);g_free(markup);
        gtk_widget_add_css_class(GTK_WIDGET(link),"tn-policy-address");
        gtk_widget_set_direction(GTK_WIDGET(link),GTK_TEXT_DIR_LTR);
    }
    void policyCode(){
        const auto json=tutorial::document();
        auto code=label(GTK_BOX(body),json.c_str(),"monospace");
        gtk_widget_set_direction(code,GTK_TEXT_DIR_LTR);
        gtk_label_set_selectable(GTK_LABEL(code),TRUE);
        gtk_widget_set_hexpand(code,TRUE);
    }
    void closeForm(){
        entry=nullptr;
        if(formRow&&localList){
            std::erase_if(adaptiveRows,[&](GtkWidget* row){return gtk_widget_is_ancestor(row,formRow);});
            gtk_list_box_remove(GTK_LIST_BOX(localList),formRow);
            for(auto row=gtk_widget_get_first_child(localList);row;row=gtk_widget_get_next_sibling(row))
                gtk_widget_set_visible(row,TRUE);
        }
        formRow=nullptr;
    }
    int firstFolder()const{return int(current.access)+int(current.share);}
    GtkBox* inlineForm(bool rename=false){
        closeForm();
        formRow=gtk_list_box_row_new();
        int index=firstFolder();
        if(rename&&renameIndex>0){
            index=renameIndex;
            if(auto row=gtk_list_box_get_row_at_index(GTK_LIST_BOX(localList),index)){
                if(gtk_widget_has_css_class(GTK_WIDGET(row),"tn-last-folder"))gtk_widget_add_css_class(formRow,"tn-last-folder");
                gtk_widget_set_visible(GTK_WIDGET(row),FALSE);
            }
        }
        gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(formRow),FALSE);
        auto* box=gtk_box_new(GTK_ORIENTATION_VERTICAL,6);inset(box,12,rename?7:10);gtk_widget_add_css_class(box,"tn-share-form");
        auto reveal=GTK_REVEALER(gtk_revealer_new());
        gtk_revealer_set_transition_type(reveal,rename?GTK_REVEALER_TRANSITION_TYPE_NONE:GTK_REVEALER_TRANSITION_TYPE_SLIDE_DOWN);
        gtk_revealer_set_transition_duration(reveal,rename?0:160);
        gtk_revealer_set_child(reveal,box);
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(formRow),GTK_WIDGET(reveal));
        gtk_list_box_insert(GTK_LIST_BOX(localList),formRow,index);
        gtk_revealer_set_reveal_child(reveal,TRUE);
        enableActions(body,false);if(editing)editActions(true);
        return GTK_BOX(box);
    }
    void cancelStop(){
        if(!pending||!formRow)return;
        int index=renameIndex;
        closeForm();enableActions(body,true);nativeForm=NativeForm::None;stableFrame();
        auto row=gtk_list_box_get_row_at_index(GTK_LIST_BOX(localList),index);
        if(row)gtk_widget_child_focus(GTK_WIDGET(row),GTK_DIR_TAB_BACKWARD);
    }
    void confirmStop(int index,const char* action){
        if(!pending||formFlow||!current.share||index<firstFolder())return;
        const size_t i=size_t(index-firstFolder());
        if(i>=current.shares.size()||string(action)!="stop:"+std::to_string(i))return;
        formFlow=true;renameIndex=index;
        nativeForm=NativeForm::Stop;selected=i;
        auto* actions=folderLine(inlineForm(true),i);
        auto* back=small(actions,tr("取消","Cancel"),"!back");
        auto* submit=small(actions,ui::share::confirmStop.get(),("!"+string(action)).c_str());
        gtk_widget_add_css_class(submit,"tn-share-danger");
        gtk_label_set_wrap(GTK_LABEL(gtk_button_get_child(GTK_BUTTON(submit))),TRUE);
        auto* keys=gtk_event_controller_key_new();
        g_signal_connect(keys,"key-pressed",G_CALLBACK(+[](GtkEventControllerKey*,guint key,guint,GdkModifierType,gpointer data)->gboolean{
            if(key!=GDK_KEY_Escape)return FALSE;
            static_cast<DrivePane*>(data)->cancelStop();return TRUE;
        }),this);
        gtk_widget_add_controller(formRow,keys);
        gtk_widget_grab_focus(back);
    }
    static bool validName(const char* name){return name&&validShareName(name);}
    void chooseDirectory(const string& caption){
        closeForm();enableActions(body,false);if(editing)editActions(true);
#ifdef TN_DRIVE_FIXTURE
        if(mock&&!g_getenv("TN_TEST_NATIVE_PICKER")){
            auto path=string(g_get_home_dir())+"/selected share";
            send(path.c_str());return;
        }
#endif
        auto* dialog=gtk_file_dialog_new();gtk_file_dialog_set_title(dialog,caption.c_str());
        auto* hold=new std::shared_ptr<DrivePane>(shared_from_this());
        gtk_file_dialog_select_folder(dialog,core->window,cancel,+[](GObject* o,GAsyncResult* r,gpointer data){
            std::unique_ptr<std::shared_ptr<DrivePane>> hold(static_cast<std::shared_ptr<DrivePane>*>(data));auto pane=*hold;
            GError* error=nullptr;auto* folder=gtk_file_dialog_select_folder_finish(GTK_FILE_DIALOG(o),r,&error);
            if(!pane->closed&&pane->pending&&pane->formFlow){
                auto* path=folder?g_file_get_path(folder):nullptr;
                if(path&&g_utf8_validate(path,-1,nullptr))pane->send(path);
                else{
                    if(folder||(error&&!g_error_matches(error,G_IO_ERROR,G_IO_ERROR_CANCELLED)&&!g_error_matches(error,GTK_DIALOG_ERROR,GTK_DIALOG_ERROR_DISMISSED)))
                        pane->core->toast(tr("无法选择本地文件夹。","Could not choose a local folder."),true);
                    pane->send(nullptr);
                }
                g_free(path);
            }
            g_clear_error(&error);g_clear_object(&folder);g_object_unref(o);
        },hold);
    }
    void editForm(bool add,const string& path,const string& name){
        auto* form=inlineForm(!add);
        if(add){
            singleLine(label(form,path.c_str(),"tn-folder-path"),PANGO_ELLIPSIZE_MIDDLE);
            label(form,tr("共享名称","Share name"),"heading");
        }
        auto* line=adaptive(form,6);
        auto* words=add?line:folderIdentity(line);
        entry=gtk_entry_new();gtk_entry_set_max_length(GTK_ENTRY(entry),128);
        gtk_entry_set_placeholder_text(GTK_ENTRY(entry),tr("共享名称","Share name"));
        gtk_accessible_update_property(GTK_ACCESSIBLE(entry),GTK_ACCESSIBLE_PROPERTY_LABEL,tr("共享名称","Share name"),-1);
        gtk_widget_set_hexpand(entry,TRUE);
        gtk_editable_set_width_chars(GTK_EDITABLE(entry),4);gtk_box_append(words,entry);gtk_editable_set_text(GTK_EDITABLE(entry),name.c_str());
        auto* actions=folderActions(line,add?GTK_ALIGN_CENTER:GTK_ALIGN_START);
        if(!add)singleLine(label(words,path.c_str(),"tn-folder-path"),PANGO_ELLIPSIZE_MIDDLE);
        if(add)label(form,tr("共享名称：小写英文字母、数字、空格、下划线或括号","Share name: lowercase letters, digits, spaces, underscores or parentheses"),"dim-label");
        small(actions,tr("取消","Cancel"),"!cancel");
        auto* submit=small(actions,add?tr("开始共享","Start sharing"):tr("保存","Save"),"!entry");gtk_widget_add_css_class(submit,"tn-primary");
        g_signal_connect(entry,"changed",G_CALLBACK(+[](GtkEditable* e,gpointer b){
            bool valid=validName(gtk_editable_get_text(e));
            gtk_widget_set_sensitive(GTK_WIDGET(b),valid);
            if(valid)gtk_widget_remove_css_class(GTK_WIDGET(e),"error");
            else gtk_widget_add_css_class(GTK_WIDGET(e),"error");
        }),submit);
        gtk_widget_set_sensitive(submit,validName(gtk_editable_get_text(GTK_EDITABLE(entry))));
        g_signal_connect(entry,"activate",G_CALLBACK(+[](GtkEntry*,gpointer b){
            if(gtk_widget_is_sensitive(GTK_WIDGET(b)))g_signal_emit_by_name(b,"clicked");
        }),submit);
        auto keys=gtk_event_controller_key_new();
        g_signal_connect(keys,"key-pressed",G_CALLBACK(+[](GtkEventControllerKey*,guint key,guint,GdkModifierType,gpointer data)->gboolean{
            if(key!=GDK_KEY_Escape)return FALSE;
            static_cast<DrivePane*>(data)->send(nullptr);return TRUE;
        }),this);
        gtk_widget_add_controller(formRow,keys);
        gtk_widget_grab_focus(entry);
        gtk_editable_select_region(GTK_EDITABLE(entry),0,-1);
    }
    void showSnapshot(DriveSnapshot next){
        const bool unchanged=homeFrame&&current.share==next.share&&current.access==next.access&&
            current.shares==next.shares&&current.note==next.note&&gtk_widget_get_first_child(body);
        current=std::move(next);nativeForm=NativeForm::None;folder.reset();
        pending=true;enableActions(body,true);
        if(!current.known)unavailable(ui::share::permissionsUnknown.get());
        else if(!current.share&&!current.access)guide();
        else{
            if(!unchanged)home();
            closeForm();enableActions(body,true);
        }
        stableFrame();
    }
    static GtkWidget* create(Core& core,const char* helper){
        auto p=std::make_shared<DrivePane>();auto root=gtk_box_new(GTK_ORIENTATION_VERTICAL,12);p->root=root;
#ifdef TN_DRIVE_FIXTURE
        if(helper&&*helper){
            p->mock=std::make_shared<Fixture>();auto& f=*p->mock;
            f.known=!g_getenv("TN_TEST_UNAVAILABLE");
            f.share=f.access=f.known&&!g_getenv("TN_TEST_SETUP_ONLY");
            if(auto cap=g_getenv("TN_TEST_CAPABILITY")){
                f.share=f.known&&!strcmp(cap,"share");
                f.access=f.known&&!strcmp(cap,"access");
            }
            if(!g_getenv("TN_TEST_EMPTY_SHARES"))f.rows={{"fixture","/demo/FixtureShare","user"}};
            auto path=string(g_get_home_dir())+"/selected share";
            g_mkdir_with_parents(path.c_str(),0700);
            g_file_set_contents((path+"/keep.txt").c_str(),"keep",-1,nullptr);
        }
#else
        (void)helper;
#endif
        p->core=&core;p->compact=core.compactLayout;
        p->body=gtk_box_new(GTK_ORIENTATION_VERTICAL,8);gtk_box_append(GTK_BOX(root),p->body);
        p->loading(ui::share::checking.get());
        auto hold=new std::shared_ptr<DrivePane>(p);
        g_object_set_data_full(G_OBJECT(root),"tn-drive",hold,[](gpointer d){auto ref=static_cast<std::shared_ptr<DrivePane>*>(d);(*ref)->stop();delete ref;});
        g_signal_connect(root,"map",G_CALLBACK(+[](GtkWidget*,gpointer data){auto p=static_cast<DrivePane*>(data);p->refresh();p->armRetry();}),p.get());
        g_signal_connect(root,"unmap",G_CALLBACK(+[](GtkWidget*,gpointer data){static_cast<DrivePane*>(data)->hidden();}),p.get());
        return root;
    }
};
