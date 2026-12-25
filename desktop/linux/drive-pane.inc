// SPDX-License-Identifier: BSD-3-Clause
// The helper performs scoped LocalAPI publication work as the desktop user. GTK renders its
// interaction in the current stack page (also works on native Wayland).
struct DrivePane:std::enable_shared_from_this<DrivePane> {
    GtkWidget *root{},*body{},*entry{},*localList{},*formRow{},*addButton{},*copyAddress{};
    bool editing=false;
    Core* core{};vector<GtkWidget*> adaptiveRows;bool compact=false;
    bool homeFrame=false,onlyGuide=false,unavailableFrame=false,canShare=false,canAccess=false;guint recheck=0;
    string issue;
    bool stable()const{return homeFrame||onlyGuide||unavailableFrame;}
    vector<string> snapshot;
    GSubprocess *process{};GDataInputStream *input{};GCancellable *cancel=g_cancellable_new();
    bool closed=false,pending=false,formFlow=false;string helper;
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
        if(recheck||closed||!visible()||(!onlyGuide&&!unavailableFrame))return;
        recheck=g_timeout_add_seconds(8,+[](gpointer data)->gboolean{
            auto s=static_cast<DrivePane*>(data);
            if(s->closed||!s->visible()||(!s->onlyGuide&&!s->unavailableFrame)){
                s->recheck=0;return G_SOURCE_REMOVE;
            }
            auto window=gtk_widget_get_root(s->root);
            if(GTK_IS_WINDOW(window)&&gtk_window_is_active(GTK_WINDOW(window)))s->refresh();
            return G_SOURCE_CONTINUE;
        },this);
    }
    void editActions(bool active){
        editing=active;
        if(addButton){
            // Reserve the native button's width and height while editing; do
            // not expose an invisible duplicate action to keyboard or AT.
            gtk_widget_set_opacity(addButton,active?0:1);
            gtk_widget_set_can_target(addButton,!active);
            gtk_widget_set_focusable(addButton,!active);
            gtk_accessible_update_state(GTK_ACCESSIBLE(addButton),GTK_ACCESSIBLE_STATE_HIDDEN,active,-1);
        }
        // WebDAV uses the already displayed fixed address, never the helper
        // pipe, so copying it cannot change the in-progress publication.
        if(active&&copyAddress)gtk_widget_set_sensitive(copyAddress,TRUE);
    }
    void stableFrame(){
        formFlow=false;editActions(false);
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
    void clear(){adaptiveRows.clear();entry=localList=formRow=addButton=copyAddress=nullptr;while(auto w=gtk_widget_get_first_child(body))gtk_box_remove(GTK_BOX(body),w);}
    void loading(const char* message){
        homeFrame=onlyGuide=unavailableFrame=false;clear();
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
        if(closed||!visible())return;
        if(!process){start();return;}
        if(pending&&stable()&&!formFlow)send("refresh");
    }
    void send(const char* value){
        if(closed || !pending || !process)return;
        pending=false;enableActions(body,false);gchar* b64=value?g_base64_encode((const guchar*)value,strlen(value)):nullptr;
        string line=string(b64?b64:"-")+"\n";g_free(b64);GError* e=nullptr;
        // Direct replies are small and the child is already blocked in readline.
        if(!g_output_stream_write_all(g_subprocess_get_stdin_pipe(process),line.data(),line.size(),nullptr,cancel,&e)){
            problem(e?e->message:"Taildrive");g_clear_error(&e);return;
        }
        // A read-only refresh must not replace an already confirmed page with
        // a guide or loading frame. Keep it until the helper supplies a result.
        if(homeFrame&&(!value||strcmp(value,"refresh"))){
            if(!editing&&value&&(!strcmp(value,"add")||g_str_has_prefix(value,"rename:")))editActions(true);
            else if(editing)editActions(true);
            formFlow=true;cancelRetry(); // keep rows visible and disabled until new workspace
        }else if(!value||strcmp(value,"refresh")||!stable()){
            formFlow=true;cancelRetry();loading(tr("正在读取…","Loading…"));
        }
        read();
    }
    GtkWidget* small(GtkBox* box,const char* caption,const char* reply){
        auto* b=gtk_button_new_with_label(caption);
        g_object_set_data_full(G_OBJECT(b),"tn-answer",g_strdup(reply),g_free);
        g_signal_connect(b,"clicked",G_CALLBACK(+[](GtkButton* w,gpointer data){
            auto* p=static_cast<DrivePane*>(data);auto* val=static_cast<const char*>(g_object_get_data(G_OBJECT(w),"tn-answer"));
            if(!gtk_widget_is_sensitive(GTK_WIDGET(w)))return;
            if(!strcmp(val,"!entry")){
                if(p->entry) {string answer=gtk_editable_get_text(GTK_EDITABLE(p->entry));p->send(answer.c_str());}
            }else{
                string answer=val;p->send(answer=="!cancel"?nullptr:answer.c_str());
            }
        }),this);
        gtk_box_append(box,b);return b;
    }
    static void inset(GtkWidget* w,int x,int y){
        gtk_widget_set_margin_start(w,x);gtk_widget_set_margin_end(w,x);
        gtk_widget_set_margin_top(w,y);gtk_widget_set_margin_bottom(w,y);
    }
    void setCompact(bool small){
        compact=small;
        for(auto row:adaptiveRows)gtk_orientable_set_orientation(GTK_ORIENTABLE(row),small?GTK_ORIENTATION_VERTICAL:GTK_ORIENTATION_HORIZONTAL);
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
    void folderRow(size_t i){
        auto* line=adaptive(listRow(),10);
        auto* identity=GTK_BOX(gtk_box_new(GTK_ORIENTATION_HORIZONTAL,10));
        gtk_widget_set_hexpand(GTK_WIDGET(identity),TRUE);gtk_box_append(line,GTK_WIDGET(identity));
        auto* ico=gtk_image_new_from_icon_name("folder-symbolic");gtk_image_set_pixel_size(GTK_IMAGE(ico),20);
        gtk_widget_add_css_class(ico,"tn-peer-icon");gtk_widget_set_valign(ico,GTK_ALIGN_START);gtk_box_append(identity,ico);
        auto* words=GTK_BOX(gtk_box_new(GTK_ORIENTATION_VERTICAL,2));gtk_widget_set_hexpand(GTK_WIDGET(words),TRUE);gtk_box_append(identity,GTK_WIDGET(words));
        auto* name=label(words,snapshot[i].c_str(),"heading");
        auto* path=label(words,snapshot[i+1].c_str(),"dim-label");
        for(auto* w:{name,path}){
            gtk_label_set_selectable(GTK_LABEL(w),TRUE);
            gtk_label_set_max_width_chars(GTK_LABEL(w),1);
            gtk_widget_set_tooltip_text(w,gtk_label_get_text(GTK_LABEL(w)));
        }
        auto* actions=GTK_BOX(gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6));
        gtk_widget_set_halign(GTK_WIDGET(actions),GTK_ALIGN_END);gtk_widget_set_valign(GTK_WIDGET(actions),GTK_ALIGN_CENTER);
        gtk_box_append(line,GTK_WIDGET(actions));
        const auto idx=std::to_string((i-3)/2);
        auto* rename=small(actions,ui::share::rename.get(),("rename:"+idx).c_str());
        auto* stop=small(actions,ui::share::stop.get(),("stop:"+idx).c_str());
        gtk_widget_add_css_class(stop,"tn-share-danger");
        gtk_widget_set_tooltip_text(stop,ui::share::stopHint.get());
        for(auto* b:{rename,stop}){
            auto desc=string(gtk_button_get_label(GTK_BUTTON(b)))+" · "+snapshot[i];
            gtk_accessible_update_property(GTK_ACCESSIBLE(b),GTK_ACCESSIBLE_PROPERTY_LABEL,desc.c_str(),-1);
        }
    }
    void home(){
        clear();homeFrame=true;onlyGuide=unavailableFrame=false;
        if(!snapshot[1].empty())label(GTK_BOX(body),snapshot[1].c_str(),"dim-label");
        localList=gtk_list_box_new();gtk_widget_add_css_class(localList,"boxed-list");gtk_widget_add_css_class(localList,"tn-section-card");gtk_widget_add_css_class(localList,"tn-share-list");
        gtk_list_box_set_selection_mode(GTK_LIST_BOX(localList),GTK_SELECTION_NONE);gtk_box_append(GTK_BOX(body),localList);
        if(canShare){
            auto* head=listRow();
            auto* bar=adaptive(head,8);
            auto* heading=label(bar,ui::share::folders.get(),"title-3");gtk_widget_set_hexpand(heading,TRUE);
            auto* add=addButton=small(bar,ui::share::add.get(),"add");gtk_widget_add_css_class(add,"tn-primary");gtk_widget_set_valign(add,GTK_ALIGN_CENTER);
            gtk_widget_set_halign(add,GTK_ALIGN_END);
            label(head,ui::share::stopHint.get(),"dim-label");
        }
        if(canAccess){
            auto* row=listRow();
            label(row,ui::share::webdavLabel.get(),"heading");
            auto* slot=adaptive(row,8);
            auto* address=label(slot,ui::share::webdavAddress,"tn-address-slot");
            gtk_label_set_selectable(GTK_LABEL(address),TRUE);
            gtk_label_set_max_width_chars(GTK_LABEL(address),1);
            gtk_widget_set_hexpand(address,TRUE);
            gtk_widget_set_direction(address,GTK_TEXT_DIR_LTR);
            auto* copy=copyAddress=gtk_button_new_with_label(ui::share::copyWebdav.get());
            gtk_widget_set_valign(copy,GTK_ALIGN_CENTER);gtk_widget_set_halign(copy,GTK_ALIGN_END);
            gtk_widget_add_css_class(copy,"tn-action");gtk_box_append(slot,copy);
            g_signal_connect(copy,"clicked",G_CALLBACK(+[](GtkWidget* button,gpointer data){
                auto* pane=static_cast<DrivePane*>(data);
                gdk_clipboard_set_text(gtk_widget_get_clipboard(button),ui::share::webdavAddress);
                pane->core->toast(ui::share::webdavCopied.get());
            }),this);
        }
        if(canShare){
            if(snapshot.size()>3){
                for(size_t i=3;i+1<snapshot.size();i+=2)folderRow(i);
            }else{
                auto* empty=listRow(14);
                if(snapshot[2].empty()||snapshot[2]==tr("\u5c1a\u672a\u5171\u4eab\u4efb\u4f55\u6587\u4ef6\u5939","No folders shared yet")){
                    label(empty,ui::share::noFolders.get(),"heading");label(empty,ui::share::emptyHint.get(),"dim-label");
                }else label(empty,snapshot[2].c_str(),"dim-label");
            }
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
        if(formRow&&localList)gtk_list_box_remove(GTK_LIST_BOX(localList),formRow);
        formRow=nullptr;
    }
    GtkBox* inlineForm(){
        closeForm();
        formRow=gtk_list_box_row_new();gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(formRow),FALSE);
        auto* box=gtk_box_new(GTK_ORIENTATION_VERTICAL,6);inset(box,12,12);gtk_widget_add_css_class(box,"tn-share-form");
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(formRow),box);
        gtk_list_box_insert(GTK_LIST_BOX(localList),formRow,canShare?1:0);
        enableActions(body,false);if(editing)editActions(true);
        return GTK_BOX(box);
    }
    static bool validName(const char* name){
        const size_t n=strlen(name);
        if(!n||n>128||name[0]==' '||name[n-1]==' ')return false;
        for(const char* p=name;*p;++p)if(!((*p>='a'&&*p<='z')||(*p>='0'&&*p<='9')||*p=='_'||*p==' '||*p=='('||*p==')'))return false;
        return true;
    }
    void chooseDirectory(const string& caption){
        closeForm();enableActions(body,false);if(editing)editActions(true);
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
    void editForm(bool add,const vector<string>& fields){
        auto* form=inlineForm();
        label(form,add?tr("添加共享","Add shared folder"):tr("重命名共享","Rename shared folder"),"heading");
        label(form,tr("文件夹","Folder"),"dim-label");
        auto* path=label(form,fields[0].c_str(),"tn-address-slot");
        gtk_label_set_selectable(GTK_LABEL(path),TRUE);gtk_label_set_max_width_chars(GTK_LABEL(path),1);
        label(form,tr("共享名称","Share name"),"heading");
        entry=gtk_entry_new();gtk_entry_set_max_length(GTK_ENTRY(entry),128);
        gtk_entry_set_placeholder_text(GTK_ENTRY(entry),tr("共享名称","Share name"));
        gtk_accessible_update_property(GTK_ACCESSIBLE(entry),GTK_ACCESSIBLE_PROPERTY_LABEL,tr("共享名称","Share name"),-1);
        gtk_box_append(form,entry);gtk_editable_set_text(GTK_EDITABLE(entry),fields[1].c_str());
        label(form,tr("共享名称：小写英文字母、数字、空格、下划线或括号","Share name: lowercase letters, digits, spaces, underscores or parentheses"),"dim-label");
        if(add)label(form,tr("哪些设备能查看或修改取决于网络管理员设置的权限；本机无法列出所有获准用户。","The network administrator sets who can view or edit this folder. This device cannot list every permitted recipient."),"dim-label");
        auto* actions=GTK_BOX(gtk_box_new(GTK_ORIENTATION_HORIZONTAL,8));gtk_widget_set_halign(GTK_WIDGET(actions),GTK_ALIGN_END);gtk_box_append(form,GTK_WIDGET(actions));
        small(actions,tr("取消","Cancel"),"!cancel");
        auto* submit=small(actions,add?tr("开始共享","Start sharing"):tr("保存","Save"),"!entry");gtk_widget_add_css_class(submit,"tn-primary");
        g_signal_connect(entry,"changed",G_CALLBACK(+[](GtkEditable* e,gpointer b){
            gtk_widget_set_sensitive(GTK_WIDGET(b),validName(gtk_editable_get_text(e)));
        }),submit);
        gtk_widget_set_sensitive(submit,validName(gtk_editable_get_text(GTK_EDITABLE(entry))));
        g_signal_connect(entry,"activate",G_CALLBACK(+[](GtkEntry*,gpointer b){
            if(gtk_widget_is_sensitive(GTK_WIDGET(b)))g_signal_emit_by_name(b,"clicked");
        }),submit);
        gtk_widget_grab_focus(entry);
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
            closeForm();enableActions(body,true);stableFrame();return;
        }
        if(homeFrame&&localList){
            formFlow=true;cancelRetry();
            if(type=="pick-folder"&&fields.size()==1){chooseDirectory(fields[0]);return;}
            if((type=="add-form"||type=="rename-form")&&fields.size()==2){editForm(type=="add-form",fields);return;}
            if(type=="info"&&fields.size()==1){
                auto* form=inlineForm();label(form,fields[0].c_str(),"tn-dot-error");
                auto* actions=GTK_BOX(gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6));gtk_widget_set_halign(GTK_WIDGET(actions),GTK_ALIGN_END);gtk_box_append(form,GTK_WIDGET(actions));
                auto* back=small(actions,tr("返回","Back"),"ok");gtk_widget_grab_focus(back);return;
            }
            problem(tr("无法读取共享操作。","Invalid sharing action."));return;
        }
        problem(tr("无法读取共享操作。","Invalid sharing action."));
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
    void start(){
        if(closed||!visible())return;
        dropHelper();formFlow=false;if(!stable())loading(ui::share::checking.get());
        GError* e=nullptr;process=g_subprocess_new(GSubprocessFlags(G_SUBPROCESS_FLAGS_STDIN_PIPE|G_SUBPROCESS_FLAGS_STDOUT_PIPE),&e,
                   "/usr/bin/python3",helper.c_str(),nullptr);
        if(!process){problem(e?e->message:"Taildrive");g_clear_error(&e);return;}
        input=g_data_input_stream_new(g_subprocess_get_stdout_pipe(process));read();
    }
    static GtkWidget* create(Core& core,const char* helper){
        auto p=std::make_shared<DrivePane>();auto root=gtk_box_new(GTK_ORIENTATION_VERTICAL,12);p->root=root;p->helper=helper;p->core=&core;p->compact=core.compactLayout;
        p->body=gtk_box_new(GTK_ORIENTATION_VERTICAL,8);gtk_box_append(GTK_BOX(root),p->body);
        p->loading(ui::share::checking.get());
        auto hold=new std::shared_ptr<DrivePane>(p);
        g_object_set_data_full(G_OBJECT(root),"tn-drive",hold,[](gpointer d){auto ref=static_cast<std::shared_ptr<DrivePane>*>(d);(*ref)->stop();delete ref;});
        g_signal_connect(root,"map",G_CALLBACK(+[](GtkWidget*,gpointer data){auto p=static_cast<DrivePane*>(data);p->refresh();p->armRetry();}),p.get());
        g_signal_connect(root,"unmap",G_CALLBACK(+[](GtkWidget*,gpointer data){static_cast<DrivePane*>(data)->hidden();}),p.get());
        return root;
    }
};
