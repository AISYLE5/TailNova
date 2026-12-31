// SPDX-License-Identifier: BSD-3-Clause
#include "upgrade-watch.hpp"

namespace tn {
namespace {
bool trustedDirectoryFd(const Fd& dir,uid_t owner){
    struct stat st{};
    return dir&&::fstat(dir.get(),&st)==0&&S_ISDIR(st.st_mode)&&st.st_uid==owner&&!(st.st_mode&(S_IWGRP|S_IWOTH));
}
Fd trustedDirectory(const string& path,uid_t owner){
    constexpr int flags=O_PATH|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC;
    if(path==installedGui){
        // Walk the complete installed path without following symlinks or
        // accepting a directory that ordinary users could replace.
        Fd dir(::open("/",flags));
        if(!trustedDirectoryFd(dir,0))return {};
        for(auto part:{"usr","lib","tailnova"}){
            dir=Fd(::openat(dir.get(),part,flags));
            if(!trustedDirectoryFd(dir,0))return {};
        }
        return dir;
    }
    auto slash=path.find_last_of('/');
    if(slash==string::npos||slash+1==path.size())return {};
    Fd dir(::open(path.substr(0,slash).c_str(),flags));
    if(!trustedDirectoryFd(dir,owner))return {};
    return dir;
}
}
bool isInstalledGui(string_view executable){
    return executable==installedGui||executable=="/usr/lib/tailnova/TailNova (deleted)";
}
Fd trustedGuiExecutable(const string& path,uid_t owner,struct stat* metadata){
    auto dir=trustedDirectory(path,owner);
    if(!dir)return {};
    Fd file(::openat(dir.get(),path.c_str()+path.find_last_of('/')+1,O_PATH|O_NOFOLLOW|O_CLOEXEC));
    struct stat st{};
    // Never execute a link, a non-executable file, an elevated binary, or a
    // file replaceable by another ordinary user. O_PATH pins the actual inode.
    if(!file||::fstat(file.get(),&st)||!S_ISREG(st.st_mode)||st.st_uid!=owner||
        (st.st_mode&(S_IWGRP|S_IWOTH|S_ISUID|S_ISGID))||!(st.st_mode&S_IXOTH))return {};
    if(metadata)*metadata=st;
    return file;
}
Fd GuiUpgradeWatch::replacement()const{
    struct stat candidate{};
    auto file=trustedGuiExecutable(path,owner,&candidate);
    if(!file||(running.st_dev==candidate.st_dev&&running.st_ino==candidate.st_ino))return {};
    return file;
}
void GuiUpgradeWatch::stop(){
    if(pending){g_source_remove(pending);pending=0;}
    if(monitor){g_signal_handlers_disconnect_by_data(monitor,this);g_file_monitor_cancel(monitor);}
    g_clear_object(&monitor);g_clear_object(&target);
    ready={};
}
void GuiUpgradeWatch::schedule(){
    if(pending)g_source_remove(pending);
    // dpkg can move/delete/restore the target in one transaction. Wait for a
    // quiet interval, then look at the actual installed inode, not event names.
    pending=g_timeout_add(900,+[](gpointer data)->gboolean {
        auto& watch=*static_cast<GuiUpgradeWatch*>(data);watch.pending=0;
        if(auto file=watch.replacement()){
            auto callback=std::move(watch.ready);
            watch.stop(); // one handoff, never a repeated restart timer
            callback(std::move(file));
        }
        return G_SOURCE_REMOVE;
    },this);
}
bool GuiUpgradeWatch::start(const string& executable,uid_t trustedOwner,const struct stat& original,std::function<void(Fd)> changed){
    stop();
    if(!trustedDirectory(executable,trustedOwner))return false;
    path=executable;owner=trustedOwner;running=original;ready=std::move(changed);
    target=g_file_new_for_path(path.c_str());
    auto* directory=g_file_get_parent(target);
    if(directory){monitor=g_file_monitor_directory(directory,G_FILE_MONITOR_WATCH_MOVES,nullptr,nullptr);g_object_unref(directory);}
    if(!monitor){stop();return false;}
    g_file_monitor_set_rate_limit(monitor,100);
    g_signal_connect(monitor,"changed",G_CALLBACK(+[](GFileMonitor*,GFile* file,GFile* other,GFileMonitorEvent,gpointer data){
        auto& watch=*static_cast<GuiUpgradeWatch*>(data);
        if((file&&g_file_equal(file,watch.target))||(other&&g_file_equal(other,watch.target)))watch.schedule();
    }),this);
    // Register before checking to cover replacement between exec and startup.
    if(replacement())schedule();
    return true;
}
void GuiUpgradeWatch::startInstalled(std::function<void(Fd)> changed){
    if(getuid()==0||getuid()!=geteuid())return;
    char executable[4096];
    auto size=::readlink("/proc/self/exe",executable,sizeof executable);
    if(size<0||size==ssize_t(sizeof executable)||!isInstalledGui(string_view(executable,size)))return;
    struct stat original{};
    if(::stat("/proc/self/exe",&original)||original.st_uid!=0||!S_ISREG(original.st_mode)||
        (original.st_mode&(S_IWGRP|S_IWOTH|S_ISUID|S_ISGID)))return;
    start(installedGui,0,original,std::move(changed));
}
}
