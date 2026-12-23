// SPDX-License-Identifier: BSD-3-Clause
// The helper performs CLI/mount work as the desktop user. GTK renders its
// interaction in the current stack page (also works on native Wayland).
struct DrivePane:std::enable_shared_from_this<DrivePane> {
    GtkWidget *root{},*body{},*entry{};
    GSubprocess *process{};GDataInputStream *input{};GCancellable *cancel=g_cancellable_new();
    bool closed=false,pending=false;string helper;
    ~DrivePane(){g_clear_object(&input);g_clear_object(&process);g_clear_object(&cancel);}
    void stop(){closed=true;g_cancellable_cancel(cancel);if(process)g_subprocess_force_exit(process);}
    static GtkWidget* label(GtkBox* b,const char* s,const char* style=nullptr){
        auto w=gtk_label_new(s);gtk_label_set_xalign(GTK_LABEL(w),0);gtk_label_set_wrap(GTK_LABEL(w),TRUE);
        if(style)gtk_widget_add_css_class(w,style);
        gtk_box_append(b,w);return w;
    }
    void clear(){entry=nullptr;while(auto w=gtk_widget_get_first_child(body))gtk_box_remove(GTK_BOX(body),w);}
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
    void action(const string& title,const string& reply,const char* icon=nullptr){
        auto b=gtk_button_new();auto box=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,12);
        if(icon)gtk_box_append(GTK_BOX(box),gtk_image_new_from_icon_name(icon));
        auto t=label(GTK_BOX(box),title.c_str());gtk_widget_set_hexpand(t,TRUE);
        gtk_box_append(GTK_BOX(box),gtk_image_new_from_icon_name("go-next-symbolic"));
        gtk_button_set_child(GTK_BUTTON(b),box);gtk_widget_add_css_class(b,"tn-work-row");
        g_object_set_data_full(G_OBJECT(b),"tn-answer",g_strdup(reply.c_str()),g_free);
        g_signal_connect(b,"clicked",G_CALLBACK(+[](GtkButton* w,gpointer data){
            auto *p=static_cast<DrivePane*>(data);auto val=static_cast<const char*>(g_object_get_data(G_OBJECT(w),"tn-answer"));
            if(!strcmp(val,"!entry")){string answer=gtk_editable_get_text(GTK_EDITABLE(p->entry));p->send(answer.c_str());}
            else {string answer=val;p->send(answer=="!cancel"?nullptr:answer.c_str());}
        }),this);gtk_box_append(GTK_BOX(body),b);
    }
    static GtkWidget* setupSteps(){
        auto group=gtk_box_new(GTK_ORIENTATION_VERTICAL,6);
        auto copy=[&](GtkBox* row,const char* text,tutorial::Part part){
            auto b=gtk_button_new_with_label(text);
            g_object_set_data_full(G_OBJECT(b),"tn-snippet",g_strdup(tutorial::snippet(part).c_str()),g_free);
            g_signal_connect(b,"clicked",G_CALLBACK(+[](GtkButton* button,gpointer){
                auto value=static_cast<const char*>(g_object_get_data(G_OBJECT(button),"tn-snippet"));
                if(value)gdk_clipboard_set_text(gtk_widget_get_clipboard(GTK_WIDGET(button)),value);
            }),nullptr);gtk_box_append(row,b);
        };
        label(GTK_BOX(group),tr("① 在 grants 前插入 nodeAttrs；已有 nodeAttrs 时，仅在它的 [ 后插入条目。",
                                "① Insert nodeAttrs before grants. If already present, insert only the entry after its opening [."));
        auto buttons=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6);
        gtk_box_append(GTK_BOX(group),buttons);
        copy(GTK_BOX(buttons),tr("复制新字段","Copy new field"),tutorial::Part::Field);
        copy(GTK_BOX(buttons),tr("只复制条目","Copy entry only"),tutorial::Part::Entry);
        label(GTK_BOX(group),tr("② 在 grants 的 [ 后插入只读授权。","② Paste the read-only rule after the opening [ of grants."));
        copy(GTK_BOX(group),tr("复制只读授权","Copy read-only rule"),tutorial::Part::Grant);
        return group;
    }
    void frame(string line){
        auto split=g_strsplit(line.c_str(),"\t",-1);vector<string> fields;
        for(int i=1;split[i];++i){gsize count=0;auto raw=g_base64_decode(split[i],&count);
            fields.emplace_back(count?(const char*)raw:"",count);g_free(raw);}
        string type=split[0]?split[0]:"";g_strfreev(split);
        if(fields.empty() || fields.size()>515){problem(tr("无法读取共享页面。","Invalid sharing page."));return;}
        clear();pending=true;bool home=type=="home"&&fields.size()==6;
        if(!home)label(GTK_BOX(body),fields[0].c_str(),"heading");
        if(type=="menu"||home){
            if(home){
                const char* icons[]={"","folder-remote-symbolic","folder-new-symbolic","folder-symbolic","drive-harddisk-symbolic","web-browser-symbolic"};
                auto option=[&](int i){action(fields[i],std::to_string(i-1),icons[i]);};
                label(GTK_BOX(body),tr("这台电脑","On this computer"),"heading");option(2);option(3);
                auto heading=label(GTK_BOX(body),tr("访问其他设备","Access other devices"),"heading");gtk_widget_set_margin_top(heading,8);option(1);option(4);
                gtk_box_append(GTK_BOX(body),gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
                label(GTK_BOX(body),fields[0].c_str(),"dim-label");option(5);gtk_box_append(GTK_BOX(body),setupSteps());
            }else for(size_t i=1;i<fields.size();++i)action(fields[i],std::to_string(i-1));
        }else if(type=="entry"){
            entry=gtk_entry_new();gtk_entry_set_max_length(GTK_ENTRY(entry),128);gtk_box_append(GTK_BOX(body),entry);
            action(tr("继续","Continue"),"!entry");gtk_widget_grab_focus(entry);
        }else if(type=="confirm")action(tr("确认","Confirm"),"yes");
        else if(type=="info"){action(tr("返回","Back"),"ok");return;}
        else {problem("Invalid form");return;}
        if(!home)action(tr("取消并返回","Cancel and go back"),"!cancel");
    }
    void read(){
        if(closed)return;
        auto hold=new std::shared_ptr<DrivePane>(shared_from_this());
        g_data_input_stream_read_line_async(input,G_PRIORITY_DEFAULT,cancel,[](GObject* obj,GAsyncResult* result,gpointer data){
            std::unique_ptr<std::shared_ptr<DrivePane>> keep(static_cast<std::shared_ptr<DrivePane>*>(data));auto self=*keep;
            gsize n=0;GError* e=nullptr;gchar* raw=g_data_input_stream_read_line_finish(G_DATA_INPUT_STREAM(obj),result,&n,&e);
            if(!self->closed){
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
        for(auto [f,v]:{std::pair{gtk_widget_set_margin_start,20},std::pair{gtk_widget_set_margin_end,20},
                        std::pair{gtk_widget_set_margin_top,16},std::pair{gtk_widget_set_margin_bottom,22}})f(root,v);
        label(GTK_BOX(root),"TAILDRIVE","caption");label(GTK_BOX(root),tr("共享文件夹","Shared folders"),"title-1");
        p->body=gtk_box_new(GTK_ORIENTATION_VERTICAL,8);gtk_box_append(GTK_BOX(root),p->body);
        auto hold=new std::shared_ptr<DrivePane>(p);
        g_object_set_data_full(G_OBJECT(root),"tn-drive",hold,[](gpointer d){auto ref=static_cast<std::shared_ptr<DrivePane>*>(d);(*ref)->stop();delete ref;});
        g_signal_connect(root,"map",G_CALLBACK(+[](GtkWidget*,gpointer data){auto s=static_cast<DrivePane*>(data);if(!s->process)s->start();}),p.get());
        return root;
    }
};
