// SPDX-License-Identifier: BSD-3-Clause
// The helper performs CLI/mount work as the desktop user. GTK renders its
// interaction in the current stack page (also works on native Wayland).
struct DrivePane:std::enable_shared_from_this<DrivePane> {
    GtkWidget *root{},*body{},*entry{},*localList{},*renameButton{},*stopButton{};
    ui::ShareArea area=ui::ShareArea::Local;
    vector<string> snapshot;
    vector<GtkWidget*> stepRows;bool narrow=false;
    void compact(bool value){
        narrow=value;
        for(auto row:stepRows)gtk_orientable_set_orientation(GTK_ORIENTABLE(row),narrow?GTK_ORIENTATION_VERTICAL:GTK_ORIENTATION_HORIZONTAL);
    }
    GSubprocess *process{};GDataInputStream *input{};GCancellable *cancel=g_cancellable_new();
    bool closed=false,pending=false;string helper;
    ~DrivePane(){g_clear_object(&input);g_clear_object(&process);g_clear_object(&cancel);}
    void stop(){closed=true;g_cancellable_cancel(cancel);if(process)g_subprocess_force_exit(process);}
    static GtkWidget* label(GtkBox* b,const char* s,const char* style=nullptr){
        auto w=gtk_label_new(s);gtk_label_set_xalign(GTK_LABEL(w),0);gtk_label_set_wrap(GTK_LABEL(w),TRUE);gtk_label_set_wrap_mode(GTK_LABEL(w),PANGO_WRAP_WORD_CHAR);
        if(style)gtk_widget_add_css_class(w,style);
        gtk_box_append(b,w);return w;
    }
    void clear(){stepRows.clear();entry=localList=renameButton=stopButton=nullptr;while(auto w=gtk_widget_get_first_child(body))gtk_box_remove(GTK_BOX(body),w);}
    void problem(const char* message){
        if(closed)return;
        pending=false;clear();label(GTK_BOX(body),message,"dim-label");
        auto b=gtk_button_new_with_label(tr("重新打开","Try again"));gtk_widget_set_halign(b,GTK_ALIGN_START);
        gtk_box_append(GTK_BOX(body),b);g_signal_connect_swapped(b,"clicked",G_CALLBACK(+[](DrivePane* p){p->start();}),this);
    }
    void send(const char* value){
        if(closed || !pending || !process)return;
        pending=false;gchar* b64=value?g_base64_encode((const guchar*)value,strlen(value)):nullptr;
        string line=string(b64?b64:"-")+"\n";g_free(b64);GError* e=nullptr;
        // Direct replies are small and the child is already blocked in readline.
        if(!g_output_stream_write_all(g_subprocess_get_stdin_pipe(process),line.data(),line.size(),nullptr,cancel,&e)){
            problem(e?e->message:"Taildrive");g_clear_error(&e);return;
        }
        clear();label(GTK_BOX(body),tr("正在读取…","Loading…"),"dim-label");read();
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
            }else if(!strcmp(val,"!rename") || !strcmp(val,"!stop")){
                auto selected=p->localList?gtk_list_box_get_selected_row(GTK_LIST_BOX(p->localList)):nullptr;
                if(selected){string command=string(val+1)+":"+std::to_string(gtk_list_box_row_get_index(selected));p->send(command.c_str());}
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
    void home(){
        clear();const bool local=area==ui::ShareArea::Local;
        auto nav=GTK_BOX(gtk_box_new(GTK_ORIENTATION_HORIZONTAL,4));gtk_box_append(GTK_BOX(body),GTK_WIDGET(nav));
        auto a=small(nav,ui::share::local.get(),"!local"),b=small(nav,ui::share::remote.get(),"!remote");
        for(auto w:{a,b}){gtk_widget_set_hexpand(w,TRUE);gtk_widget_add_css_class(w,"tn-share-tab");
            gtk_accessible_update_state(GTK_ACCESSIBLE(w),GTK_ACCESSIBLE_STATE_PRESSED,(w==a)==local,-1);}
        gtk_widget_add_css_class(local?a:b,"tn-current");
        auto refresh=small(nav,ui::share::refresh.get(),"refresh");
        gtk_button_set_icon_name(GTK_BUTTON(refresh),"view-refresh-symbolic");gtk_widget_set_tooltip_text(refresh,ui::share::refresh.get());
        gtk_accessible_update_property(GTK_ACCESSIBLE(refresh),GTK_ACCESSIBLE_PROPERTY_LABEL,ui::share::refresh.get(),-1);
        if(!snapshot[1].empty())label(GTK_BOX(body),snapshot[1].c_str(),"dim-label");
        if(local){
            label(GTK_BOX(body),tr("本机共享","On this computer"),"heading");
            label(GTK_BOX(body),tr("只有你主动选择的目录才会出现在这里。","Only folders you choose appear here."),"dim-label");
            auto commands=addCard(body);
            action(ui::share::add.get(),"add","folder-new-symbolic",commands,snapshot[2].c_str());
            if(snapshot.size()>3){
                localList=gtk_list_box_new();gtk_widget_add_css_class(localList,"boxed-list");gtk_widget_add_css_class(localList,"tn-share-list");
                gtk_list_box_set_selection_mode(GTK_LIST_BOX(localList),GTK_SELECTION_SINGLE);
                gtk_box_append(GTK_BOX(body),localList);
                for(size_t i=3;i+1<snapshot.size();i+=2){
                    auto row=gtk_list_box_row_new(),lines=gtk_box_new(GTK_ORIENTATION_VERTICAL,2);
                    for(auto side:{gtk_widget_set_margin_start,gtk_widget_set_margin_end})side(lines,12);
                    for(auto side:{gtk_widget_set_margin_top,gtk_widget_set_margin_bottom})side(lines,6);
                    label(GTK_BOX(lines),snapshot[i].c_str());label(GTK_BOX(lines),snapshot[i+1].c_str(),"dim-label");
                    gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row),lines);gtk_list_box_append(GTK_LIST_BOX(localList),row);
                }
                auto tools=GTK_BOX(gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6));gtk_box_append(GTK_BOX(body),GTK_WIDGET(tools));
                renameButton=small(tools,ui::share::rename.get(),"!rename");stopButton=small(tools,ui::share::stop.get(),"!stop");
                gtk_widget_set_sensitive(renameButton,FALSE);gtk_widget_set_sensitive(stopButton,FALSE);
                g_signal_connect(localList,"row-selected",G_CALLBACK(+[](GtkListBox*,GtkListBoxRow* row,gpointer data){
                    auto p=static_cast<DrivePane*>(data);if(!p->renameButton||!p->stopButton)return;
                    gtk_widget_set_sensitive(p->renameButton,row!=nullptr);gtk_widget_set_sensitive(p->stopButton,row!=nullptr);
                }),this);
            }
        }else{
            label(GTK_BOX(body),ui::share::remote.get(),"heading");
            label(GTK_BOX(body),tr("点「浏览共享」选择电脑和文件夹，挂载是可选操作。","Browse to choose a computer and folder. Mounting is optional."),"dim-label");
            auto card=addCard(body);action(ui::share::browse.get(),"browse","folder-remote-symbolic",card);
            action(ui::share::mounts.get(),"advanced","drive-harddisk-symbolic",card);
        }
        gtk_box_append(GTK_BOX(body),gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
        auto setup=GTK_BOX(gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6));gtk_box_append(GTK_BOX(body),GTK_WIDGET(setup));
        gtk_widget_set_hexpand(label(setup,ui::share::firstRun.get(),"heading"),TRUE);small(setup,ui::share::console.get(),"console");
        gtk_box_append(GTK_BOX(body),setupSteps());label(GTK_BOX(body),snapshot[0].c_str(),"dim-label");
    }
    GtkWidget* setupSteps(){
        auto group=gtk_box_new(GTK_ORIENTATION_VERTICAL,6);
        auto copy=[&](GtkBox* row,const char* text,tutorial::Part part){
            auto b=gtk_button_new_with_label(text);
            g_object_set_data_full(G_OBJECT(b),"tn-snippet",g_strdup(tutorial::snippet(part).c_str()),g_free);
            g_signal_connect(b,"clicked",G_CALLBACK(+[](GtkButton* button,gpointer){
                auto value=static_cast<const char*>(g_object_get_data(G_OBJECT(button),"tn-snippet"));
                if(value)gdk_clipboard_set_text(gtk_widget_get_clipboard(GTK_WIDGET(button)),value);
            }),nullptr);gtk_box_append(row,b);
        };
        auto step=[&](const char* hint){
            auto row=gtk_box_new(narrow?GTK_ORIENTATION_VERTICAL:GTK_ORIENTATION_HORIZONTAL,6);stepRows.push_back(row);
            gtk_box_append(GTK_BOX(group),row);auto text=label(GTK_BOX(row),hint);gtk_widget_set_hexpand(text,TRUE);
            auto actions=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,4);gtk_widget_set_halign(actions,GTK_ALIGN_START);
            gtk_widget_set_valign(actions,GTK_ALIGN_CENTER);gtk_box_append(GTK_BOX(row),actions);return GTK_BOX(actions);
        };
        auto buttons=step(tr("① 在 grants 前插入 nodeAttrs；已有 nodeAttrs 时，仅在它的 [ 后插入条目。",
                                "① Insert nodeAttrs before grants. If already present, insert only the entry after its opening [."));
        copy(GTK_BOX(buttons),tr("复制新字段","Copy new field"),tutorial::Part::Field);
        copy(GTK_BOX(buttons),tr("只复制条目","Copy entry only"),tutorial::Part::Entry);
        auto grant=step(tr("② 在 grants 的 [ 后插入只读授权。","② Paste the read-only rule after the opening [ of grants."));
        copy(grant,ui::share::copyGrant.get(),tutorial::Part::Grant);
        return group;
    }
    void frame(string line){
        auto split=g_strsplit(line.c_str(),"\t",-1);vector<string> fields;
        for(int i=1;split[i];++i){gsize count=0;auto raw=g_base64_decode(split[i],&count);
            fields.emplace_back(count?(const char*)raw:"",count);g_free(raw);}
        string type=split[0]?split[0]:"";g_strfreev(split);
        bool workspace=type=="workspace";
        if(fields.empty() || (workspace?(fields.size()<3||fields.size()%2!=1):fields.size()>515)){problem(tr("无法读取共享页面。","Invalid sharing page."));return;}
        clear();pending=true;
        if(workspace){snapshot=std::move(fields);home();return;}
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
    void start(){
        if(closed)return;
        if(process)g_subprocess_force_exit(process);
        g_clear_object(&input);g_clear_object(&process);
        clear();GError* e=nullptr;process=g_subprocess_new(GSubprocessFlags(G_SUBPROCESS_FLAGS_STDIN_PIPE|G_SUBPROCESS_FLAGS_STDOUT_PIPE),&e,
                   "/usr/bin/python3",helper.c_str(),nullptr);
        if(!process){problem(e?e->message:"Taildrive");g_clear_error(&e);return;}
        input=g_data_input_stream_new(g_subprocess_get_stdout_pipe(process));read();
    }
    static GtkWidget* create(const char* helper){
        auto p=std::make_shared<DrivePane>();auto root=gtk_box_new(GTK_ORIENTATION_VERTICAL,12);p->root=root;p->helper=helper;
        p->body=gtk_box_new(GTK_ORIENTATION_VERTICAL,8);gtk_box_append(GTK_BOX(root),p->body);
        auto hold=new std::shared_ptr<DrivePane>(p);
        g_object_set_data_full(G_OBJECT(root),"tn-drive",hold,[](gpointer d){auto ref=static_cast<std::shared_ptr<DrivePane>*>(d);(*ref)->stop();delete ref;});
        g_signal_connect(root,"map",G_CALLBACK(+[](GtkWidget*,gpointer data){auto s=static_cast<DrivePane*>(data);if(!s->process)s->start();}),p.get());
        return root;
    }
};
