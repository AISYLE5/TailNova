// SPDX-License-Identifier: BSD-3-Clause
// The helper performs scoped LocalAPI publication work as the desktop user. GTK renders its
// interaction in the current stack page (also works on native Wayland).
struct DrivePane:std::enable_shared_from_this<DrivePane> {
    GtkWidget *root{},*body{},*entry{},*localList{};
    GtkWidget *hero{};bool homeFrame=false,onlyGuide=false,unavailableFrame=false,canShare=false,canAccess=false;guint recheck=0;
    string issue;
    bool stable()const{return homeFrame||onlyGuide||unavailableFrame;}
    ui::ShareArea area=ui::ShareArea::Local;
    vector<string> snapshot;
    GSubprocess *process{};GDataInputStream *input{};GCancellable *cancel=g_cancellable_new();
    bool closed=false,pending=false,suspended=false,formFlow=false;string helper;
    ~DrivePane(){g_clear_object(&input);g_clear_object(&process);g_clear_object(&cancel);}
    void cancelRetry(){if(recheck){g_source_remove(recheck);recheck=0;}}
    // A cached stable frame may remain visible while a fresh helper starts or
    // rechecks permissions. Disable its actions (not the folder text) until
    // that helper has supplied a new workspace; never replay a stale row index.
    static void enableActions(GtkWidget* widget,bool enabled){
        if(GTK_IS_BUTTON(widget)||GTK_IS_MENU_BUTTON(widget)||GTK_IS_ENTRY(widget)){
            gtk_widget_set_sensitive(widget,enabled);return;
        }
        for(auto child=gtk_widget_get_first_child(widget);child;child=gtk_widget_get_next_sibling(child))enableActions(child,enabled);
    }
    void dropHelper(){pending=false;if(body&&!closed)enableActions(body,false);if(process)g_subprocess_force_exit(process);g_clear_object(&input);g_clear_object(&process);}
    void stop(){closed=true;cancelRetry();g_cancellable_cancel(cancel);dropHelper();}
    bool visible()const{
        if(!gtk_widget_get_mapped(root))return false;
        auto* top=gtk_widget_get_root(root);
        auto* surface=GTK_IS_NATIVE(top)?gtk_native_get_surface(GTK_NATIVE(top)):nullptr;
        return !surface||!GDK_IS_TOPLEVEL(surface)||!(gdk_toplevel_get_state(GDK_TOPLEVEL(surface))&GDK_TOPLEVEL_STATE_MINIMIZED);
    }
    void windowHidden(){hidden();} // preserve an in-progress edit/write, never interrupt it on minimize
    void armRetry(){
        if(recheck||closed||suspended||!visible()||(!onlyGuide&&!unavailableFrame))return;
        recheck=g_timeout_add_seconds(8,+[](gpointer data)->gboolean{
            auto s=static_cast<DrivePane*>(data);
            if(s->closed||s->suspended||!s->visible()||(!s->onlyGuide&&!s->unavailableFrame)){
                s->recheck=0;return G_SOURCE_REMOVE;
            }
            auto window=gtk_widget_get_root(s->root);
            if(GTK_IS_WINDOW(window)&&gtk_window_is_active(GTK_WINDOW(window)))s->refresh();
            return G_SOURCE_CONTINUE;
        },this);
    }
    void stableFrame(){
        formFlow=false;
        if(!visible()){cancelRetry();dropHelper();return;}
        if(onlyGuide||unavailableFrame)armRetry();else cancelRetry();
    }
    void hidden(){
        cancelRetry();
        // A pending confirmation or text-entry form belongs to the current
        // workspace and survives a tab change. An idle/read-only helper does not.
        if(!formFlow)dropHelper();
    }
    static GtkWidget* label(GtkBox* b,const char* s,const char* style=nullptr){
        auto w=gtk_label_new(s);gtk_label_set_xalign(GTK_LABEL(w),0);gtk_label_set_wrap(GTK_LABEL(w),TRUE);gtk_label_set_wrap_mode(GTK_LABEL(w),PANGO_WRAP_WORD_CHAR);
        if(style)gtk_widget_add_css_class(w,style);
        gtk_box_append(b,w);return w;
    }
    void clear(){entry=localList=nullptr;while(auto w=gtk_widget_get_first_child(body))gtk_box_remove(GTK_BOX(body),w);}
    void loading(const char* message){
        homeFrame=onlyGuide=unavailableFrame=false;clear();if(hero)gtk_widget_set_visible(hero,TRUE);
        label(GTK_BOX(body),message,"dim-label");
    }
    void unavailable(const char* message){
        canShare=canAccess=false;snapshot.clear();
        if(unavailableFrame&&issue==message&&gtk_widget_get_first_child(body))return;
        issue=message;loading(issue.c_str());unavailableFrame=true;
        auto b=gtk_button_new_with_label(tr("重试","Try again"));gtk_widget_set_halign(b,GTK_ALIGN_START);
        gtk_box_append(GTK_BOX(body),b);g_signal_connect_swapped(b,"clicked",G_CALLBACK(+[](DrivePane* p){p->refresh();}),this);
    }
    void problem(const char* message){
        if(closed)return;
        dropHelper();unavailable(message);stableFrame();
        if(visible())enableActions(body,true); // retry is local, not a helper command
    }
    // Global refresh updates an already-open sharing workspace without losing
    // an in-progress rename or confirmation form.
    void refresh(){
        if(closed||suspended||!visible())return;
        if(!process){start();return;}
        if(pending&&stable())send("refresh");
    }
    void send(const char* value){
        if(closed || suspended || !pending || !process)return;
        pending=false;enableActions(body,false);gchar* b64=value?g_base64_encode((const guchar*)value,strlen(value)):nullptr;
        string line=string(b64?b64:"-")+"\n";g_free(b64);GError* e=nullptr;
        // Direct replies are small and the child is already blocked in readline.
        if(!g_output_stream_write_all(g_subprocess_get_stdin_pipe(process),line.data(),line.size(),nullptr,cancel,&e)){
            problem(e?e->message:"Taildrive");g_clear_error(&e);return;
        }
        // A read-only refresh must not replace an already confirmed page with
        // a guide or loading frame. Keep it until the helper supplies a result.
        if(!value||strcmp(value,"refresh")||!stable()){
            formFlow=true;cancelRetry();loading(tr("正在读取…","Loading…"));
        }
        read();
    }
    GtkWidget* action(const string& title,const string& reply,const char* icon=nullptr,GtkWidget* card=nullptr,const char* subtitle=nullptr){
        auto b=gtk_button_new();auto box=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,12);
        if(icon)gtk_box_append(GTK_BOX(box),gtk_image_new_from_icon_name(icon));
        auto words=gtk_box_new(GTK_ORIENTATION_VERTICAL,3);gtk_widget_set_hexpand(words,TRUE);gtk_box_append(GTK_BOX(box),words);
        label(GTK_BOX(words),title.c_str());if(subtitle&&*subtitle)label(GTK_BOX(words),subtitle,"dim-label");
        gtk_box_append(GTK_BOX(box),gtk_image_new_from_icon_name("go-next-symbolic"));
        gtk_button_set_child(GTK_BUTTON(b),box);gtk_widget_add_css_class(b,"tn-work-row");
        g_object_set_data_full(G_OBJECT(b),"tn-answer",g_strdup(reply.c_str()),g_free);
        g_signal_connect(b,"clicked",G_CALLBACK(+[](GtkButton* w,gpointer data){
            auto *p=static_cast<DrivePane*>(data);auto val=static_cast<const char*>(g_object_get_data(G_OBJECT(w),"tn-answer"));
            if(!strcmp(val,"!local") || !strcmp(val,"!remote")){
                const auto target=!strcmp(val,"!local")?ui::ShareArea::Local:ui::ShareArea::Remote;
                if(target!=p->area){p->area=target;p->home();}
            }else if(!strcmp(val,"!entry")){string answer=gtk_editable_get_text(GTK_EDITABLE(p->entry));p->send(answer.c_str());}
            else {string answer=val;p->send(answer=="!cancel"?nullptr:answer.c_str());}
        }),this);if(card&&GTK_IS_LIST_BOX(card))gtk_list_box_append(GTK_LIST_BOX(card),b);else gtk_box_append(GTK_BOX(card?card:body),b);return b;
    }
    GtkWidget* small(GtkBox* box,const char* caption,const char* reply){
        auto b=action(caption,reply,nullptr,GTK_WIDGET(box));
        gtk_button_set_label(GTK_BUTTON(b),caption);
        gtk_widget_remove_css_class(b,"tn-work-row");
        return b;
    }
    static void inset(GtkWidget* w,int x,int y){
        gtk_widget_set_margin_start(w,x);gtk_widget_set_margin_end(w,x);
        gtk_widget_set_margin_top(w,y);gtk_widget_set_margin_bottom(w,y);
    }
    void folderRow(size_t i){
        auto row=gtk_list_box_row_new();gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row),FALSE);
        auto line=GTK_BOX(gtk_box_new(GTK_ORIENTATION_HORIZONTAL,10));inset(GTK_WIDGET(line),12,8);
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row),GTK_WIDGET(line));gtk_list_box_append(GTK_LIST_BOX(localList),row);
        auto ico=gtk_image_new_from_icon_name("folder-symbolic");gtk_image_set_pixel_size(GTK_IMAGE(ico),20);gtk_box_append(line,ico);
        auto words=GTK_BOX(gtk_box_new(GTK_ORIENTATION_VERTICAL,2));gtk_widget_set_hexpand(GTK_WIDGET(words),TRUE);gtk_box_append(line,GTK_WIDGET(words));
        auto name=label(words,snapshot[i].c_str(),"heading"),path=label(words,snapshot[i+1].c_str(),"dim-label");
        for(auto w:{name,path}){gtk_label_set_wrap(GTK_LABEL(w),FALSE);gtk_label_set_ellipsize(GTK_LABEL(w),PANGO_ELLIPSIZE_MIDDLE);
            gtk_label_set_max_width_chars(GTK_LABEL(w),1);gtk_widget_set_tooltip_text(w,gtk_label_get_text(GTK_LABEL(w)));}
        auto menu=GTK_MENU_BUTTON(gtk_menu_button_new());gtk_menu_button_set_icon_name(menu,"view-more-symbolic");
        gtk_menu_button_set_has_frame(menu,FALSE);gtk_widget_set_valign(GTK_WIDGET(menu),GTK_ALIGN_CENTER);gtk_box_append(line,GTK_WIDGET(menu));
        const std::string desc=std::string(ui::share::more.get())+" · "+snapshot[i];
        gtk_widget_set_tooltip_text(GTK_WIDGET(menu),desc.c_str());gtk_accessible_update_property(GTK_ACCESSIBLE(menu),GTK_ACCESSIBLE_PROPERTY_LABEL,desc.c_str(),-1);
        auto pop=gtk_popover_new();auto items=GTK_BOX(gtk_box_new(GTK_ORIENTATION_VERTICAL,2));inset(GTK_WIDGET(items),4,4);
        gtk_popover_set_child(GTK_POPOVER(pop),GTK_WIDGET(items));gtk_menu_button_set_popover(menu,pop);
        const std::string idx=std::to_string((i-3)/2);
        for(auto item:{std::pair{ui::share::rename.get(),std::string("rename:")+idx},std::pair{ui::share::stop.get(),std::string("stop:")+idx}}){
            auto b=gtk_button_new_with_label(item.first);gtk_widget_add_css_class(b,"flat");gtk_box_append(items,b);
            g_object_set_data_full(G_OBJECT(b),"tn-row-action",g_strdup(item.second.c_str()),g_free);
            g_signal_connect(b,"clicked",G_CALLBACK(+[](GtkButton* b,gpointer data){
                std::string cmd=static_cast<const char*>(g_object_get_data(G_OBJECT(b),"tn-row-action"));
                auto pop=gtk_widget_get_ancestor(GTK_WIDGET(b),GTK_TYPE_POPOVER);if(pop)gtk_popover_popdown(GTK_POPOVER(pop));
                static_cast<DrivePane*>(data)->send(cmd.c_str());
            }),this);
        }
        auto right=gtk_gesture_click_new();gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(right),GDK_BUTTON_SECONDARY);
        g_signal_connect_swapped(right,"pressed",G_CALLBACK(+[](GtkMenuButton* b){gtk_menu_button_popup(b);}),menu);
        gtk_widget_add_controller(row,GTK_EVENT_CONTROLLER(right));
    }
    void home(){
        clear();homeFrame=true;onlyGuide=unavailableFrame=false;if(hero)gtk_widget_set_visible(hero,TRUE);
        if(!canShare)area=ui::ShareArea::Remote;else if(!canAccess)area=ui::ShareArea::Local;
        const bool local=area==ui::ShareArea::Local;
        auto nav=GTK_BOX(gtk_box_new(GTK_ORIENTATION_HORIZONTAL,4));gtk_widget_set_margin_bottom(GTK_WIDGET(nav),8);gtk_box_append(GTK_BOX(body),GTK_WIDGET(nav));
        auto a=small(nav,ui::share::local.get(),"!local"),b=small(nav,ui::share::remote.get(),"!remote");
        for(auto w:{a,b}){gtk_widget_add_css_class(w,"tn-share-tab");
            gtk_accessible_update_state(GTK_ACCESSIBLE(w),GTK_ACCESSIBLE_STATE_PRESSED,(w==a)==local,-1);}
        gtk_widget_add_css_class(local?a:b,"tn-current");
        gtk_widget_set_visible(a,canShare);gtk_widget_set_visible(b,canAccess);
        if(!snapshot[1].empty())label(GTK_BOX(body),snapshot[1].c_str(),"dim-label");
        if(local){
            auto bar=GTK_BOX(gtk_box_new(GTK_ORIENTATION_HORIZONTAL,8));gtk_box_append(GTK_BOX(body),GTK_WIDGET(bar));
            auto heading=label(bar,ui::share::folders.get(),"title-3");gtk_widget_set_hexpand(heading,TRUE);
            auto add=small(bar,ui::share::add.get(),"add");gtk_widget_add_css_class(add,"tn-action");
            if(snapshot.size()>3){
                localList=gtk_list_box_new();gtk_widget_add_css_class(localList,"boxed-list");gtk_widget_add_css_class(localList,"tn-share-list");
                gtk_list_box_set_selection_mode(GTK_LIST_BOX(localList),GTK_SELECTION_NONE);gtk_box_append(GTK_BOX(body),localList);
                for(size_t i=3;i+1<snapshot.size();i+=2)folderRow(i);
            }else{
                auto empty=GTK_BOX(gtk_box_new(GTK_ORIENTATION_VERTICAL,4));gtk_widget_add_css_class(GTK_WIDGET(empty),"tn-empty");
                gtk_box_append(GTK_BOX(body),GTK_WIDGET(empty));
                if(snapshot[2].empty()||snapshot[2]==tr("尚未共享任何文件夹","No folders shared yet")){
                    label(empty,ui::share::noFolders.get(),"heading");label(empty,ui::share::emptyHint.get(),"dim-label");
                }else label(empty,snapshot[2].c_str(),"dim-label");
            }
        }else{
            label(GTK_BOX(body),tr("WebDAV 地址","WebDAV address"),"title-3");
            auto url=label(GTK_BOX(body),ui::share::webdavAddress,"monospace");
            gtk_label_set_selectable(GTK_LABEL(url),TRUE);
            gtk_widget_set_direction(url,GTK_TEXT_DIR_LTR);
            label(GTK_BOX(body),tr("使用支持 WebDAV 的客户端访问共享。","Use a WebDAV client to access shared folders."),"dim-label");
            auto copy=gtk_button_new_with_label(ui::share::copyWebdav.get());
            gtk_widget_set_halign(copy,GTK_ALIGN_START);gtk_widget_add_css_class(copy,"tn-action");
            gtk_box_append(GTK_BOX(body),copy);
            g_signal_connect(copy,"clicked",G_CALLBACK(+[](GtkWidget* button,gpointer){
                gdk_clipboard_set_text(gtk_widget_get_clipboard(button),ui::share::webdavAddress);
            }),nullptr);
        }
    }
    void guide(){
        if(onlyGuide&&gtk_widget_get_first_child(body))return;
        clear();homeFrame=unavailableFrame=false;onlyGuide=true;if(hero)gtk_widget_set_visible(hero,FALSE);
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
    void frame(string line){
        auto split=g_strsplit(line.c_str(),"\t",-1);vector<string> fields;
        for(int i=1;split[i];++i){gsize count=0;auto raw=g_base64_decode(split[i],&count);
            fields.emplace_back(count?(const char*)raw:"",count);g_free(raw);}
        string type=split[0]?split[0]:"";g_strfreev(split);
        bool workspace=type=="workspace"||type=="workspace-local"||type=="workspace-remote";
        if(fields.empty() || (workspace?(fields.size()<3||fields.size()%2!=1):fields.size()>515)){problem(tr("无法读取共享页面。","Invalid sharing page."));return;}
        pending=true;enableActions(body,true);
        if(type=="setup"){canShare=canAccess=false;snapshot.clear();guide();stableFrame();return;}
        if(type=="unavailable"){unavailable(ui::share::permissionsUnknown.get());stableFrame();return;}
        if(workspace){
            const bool share=type!="workspace-remote",access=type!="workspace-local";
            if(!(homeFrame&&canShare==share&&canAccess==access&&snapshot==fields&&gtk_widget_get_first_child(body))){
                canShare=share;canAccess=access;snapshot=std::move(fields);home();
            }
            stableFrame();return;
        }
        formFlow=true;cancelRetry();homeFrame=onlyGuide=unavailableFrame=false;clear();if(hero)gtk_widget_set_visible(hero,TRUE);
        label(GTK_BOX(body),fields[0].c_str(),"heading");
        if(type=="menu"){
            for(size_t i=1;i<fields.size();++i)action(fields[i],std::to_string(i-1));
        }else if(type=="entry"){
            entry=gtk_entry_new();gtk_entry_set_max_length(GTK_ENTRY(entry),128);gtk_box_append(GTK_BOX(body),entry);
            action(tr("继续","Continue"),"!entry");gtk_widget_grab_focus(entry);
        }else if(type=="confirm")action(tr("确认","Confirm"),"yes");
        else if(type=="info"){action(tr("返回","Back"),"ok");return;}
        else {problem("Invalid form");return;}
        action(tr("取消并返回","Cancel and go back"),"!cancel");
    }
    void read(){
        if(closed)return;
        auto hold=new std::shared_ptr<DrivePane>(shared_from_this());
        g_data_input_stream_read_line_async(input,G_PRIORITY_DEFAULT,cancel,[](GObject* obj,GAsyncResult* result,gpointer data){
            std::unique_ptr<std::shared_ptr<DrivePane>> keep(static_cast<std::shared_ptr<DrivePane>*>(data));auto self=*keep;
            gsize n=0;GError* e=nullptr;gchar* raw=g_data_input_stream_read_line_finish(G_DATA_INPUT_STREAM(obj),result,&n,&e);
            if(!self->closed && self->input==G_DATA_INPUT_STREAM(obj)){
                if(!raw || n>4*1024*1024)self->problem(e?e->message:tr("共享页面已关闭。","Sharing page closed."));
                else self->frame(string(raw,n));
            }
            g_clear_error(&e);g_free(raw);
        },hold);
    }
    void suspendForSwitch(){
        suspended=true;formFlow=false;cancelRetry();dropHelper();
        canShare=canAccess=false;snapshot.clear();loading(tr("正在切换内核…","Switching core…"));
    }
    void resumeAfterSwitch(){
        suspended=false;
        if(visible())start();
    }
    void start(){
        if(closed||suspended||!visible())return;
        dropHelper();formFlow=false;if(!stable())loading(ui::share::checking.get());
        GError* e=nullptr;process=g_subprocess_new(GSubprocessFlags(G_SUBPROCESS_FLAGS_STDIN_PIPE|G_SUBPROCESS_FLAGS_STDOUT_PIPE),&e,
                   "/usr/bin/python3",helper.c_str(),nullptr);
        if(!process){problem(e?e->message:"Taildrive");g_clear_error(&e);return;}
        input=g_data_input_stream_new(g_subprocess_get_stdout_pipe(process));read();
    }
    static GtkWidget* create(const char* helper){
        auto p=std::make_shared<DrivePane>();auto root=gtk_box_new(GTK_ORIENTATION_VERTICAL,12);p->root=root;p->helper=helper;
        p->body=gtk_box_new(GTK_ORIENTATION_VERTICAL,8);gtk_box_append(GTK_BOX(root),p->body);
        p->loading(ui::share::checking.get());
        auto hold=new std::shared_ptr<DrivePane>(p);
        g_object_set_data_full(G_OBJECT(root),"tn-drive",hold,[](gpointer d){auto ref=static_cast<std::shared_ptr<DrivePane>*>(d);(*ref)->stop();delete ref;});
        g_signal_connect(root,"map",G_CALLBACK(+[](GtkWidget*,gpointer data){auto p=static_cast<DrivePane*>(data);p->refresh();p->armRetry();}),p.get());
        g_signal_connect(root,"unmap",G_CALLBACK(+[](GtkWidget*,gpointer data){static_cast<DrivePane*>(data)->hidden();}),p.get());
        return root;
    }
};
