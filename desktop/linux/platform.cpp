// SPDX-License-Identifier: BSD-3-Clause
#include "native.hpp"
#include <algorithm>
#include <glib/gstdio.h>
#include <net/if.h>
#include <sys/ioctl.h>
#include <sys/stat.h>

namespace tn {
namespace {
string configFile() {
    char* path = g_build_filename(g_get_user_config_dir(), "tailnova", "config.ini", nullptr);
    string result = path ? path : "";
    g_free(path);
    return result;
}

bool parseAcceleratorParts(const string& accelerator, unsigned& modifiers, string& key) {
    modifiers = 0;
    size_t pos = 0;
    while (pos < accelerator.size() && accelerator[pos] == '<') {
        auto end = accelerator.find('>', pos + 1);
        if (end == string::npos) return false;
        auto name = accelerator.substr(pos + 1, end - pos - 1);
        for (auto& ch : name) ch = char(g_ascii_tolower(ch));
        if (name == "control" || name == "ctrl" || name == "primary") modifiers |= Shortcut::Ctrl;
        else if (name == "shift") modifiers |= Shortcut::Shift;
        else if (name == "alt" || name == "mod1") modifiers |= Shortcut::Alt;
        else if (name == "super" || name == "meta" || name == "mod4") modifiers |= Shortcut::Super;
        else return false;
        pos = end + 1;
    }
    key = accelerator.substr(pos);
    return !key.empty() && key.size() <= 16 && key.find_first_of("<>") == string::npos;
}

string xkbKeyName(string key) {
    if (key.size() == 1) return string(1, char(g_ascii_tolower(key[0])));
    struct Mapping {
        const char* gtk;
        const char* xkb;
    };
    static constexpr Mapping names[] = {
        {"space", "space"}, {"Return", "Return"}, {"Tab", "Tab"}, {"Escape", "Escape"},
        {"BackSpace", "BackSpace"}, {"Delete", "Delete"}, {"Insert", "Insert"},
        {"Home", "Home"}, {"End", "End"}, {"Page_Up", "Prior"}, {"Page_Down", "Next"},
        {"Left", "Left"}, {"Right", "Right"}, {"Up", "Up"}, {"Down", "Down"},
    };
    for (const auto& entry : names)
        if (g_ascii_strcasecmp(key.c_str(), entry.gtk) == 0) return entry.xkb;
    if ((key[0] == 'F' || key[0] == 'f') && key.size() > 1 &&
        key.find_first_not_of("0123456789", 1) == string::npos)
        return "F" + key.substr(1);
    return key;
}

string desktopExecQuote(string value) {
    string escaped;
    for (char ch : value) {
        if (ch == '\\' || ch == '"' || ch == '`' || ch == '$') escaped.push_back('\\');
        escaped.push_back(ch);
    }
    return "\"" + escaped + "\"";
}
} // namespace

string cli() {
    return "/usr/lib/tailnova/core/tailscale";
}

Adapter tailAdapter() { return adapterFor(Backend::Private); }

Adapter adapterFor(Backend mode) {
    if (mode == Backend::Unavailable) return {};
    const auto* interfaceName = "tailnova0";
    unsigned index = if_nametoindex(interfaceName);
    if (!index) return {};
    Fd sock(::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0));
    if (!sock) return {};
    ifreq request{};
    g_strlcpy(request.ifr_name, interfaceName, IFNAMSIZ);
    if (::ioctl(sock.get(), SIOCGIFFLAGS, &request) < 0 || !(request.ifr_flags & IFF_UP)) return {};
    ifreq addressRequest{};
    g_strlcpy(addressRequest.ifr_name, interfaceName, IFNAMSIZ);
    if (::ioctl(sock.get(), SIOCGIFADDR, &addressRequest) < 0) return {};
    auto* address = reinterpret_cast<sockaddr_in*>(&addressRequest.ifr_addr);
    char buffer[INET_ADDRSTRLEN]{};
    if (!inet_ntop(AF_INET, &address->sin_addr, buffer, sizeof buffer)) return {};
    string ip = buffer;
    return tailnetAddress(ntohl(address->sin_addr.s_addr)) ? Adapter{ip, index} : Adapter{};
}

string defaultReceiveDir() {
    const char* downloads = g_get_user_special_dir(G_USER_DIRECTORY_DOWNLOAD);
    string base;
    if (downloads && *downloads && strcmp(downloads, g_get_home_dir()) != 0) {
        base = downloads;
    } else {
        char* fallback = g_build_filename(g_get_home_dir(), "Downloads", nullptr);
        base = fallback ? fallback : "";
        g_free(fallback);
    }
    char* path = g_build_filename(base.c_str(), "TailNova", nullptr);
    string result = path ? path : "";
    g_free(path);
    return result;
}

Settings loadSettings() {
    Settings settings;
    settings.receiveDir = defaultReceiveDir();
    GKeyFile* file = g_key_file_new();
    Finally free{[&] { g_key_file_free(file); }};
    if (!g_key_file_load_from_file(file, configFile().c_str(), G_KEY_FILE_NONE, nullptr)) return settings;
    if(char* value=g_key_file_get_string(file,"general","send_mode",nullptr)){
        settings.sendMode=!strcmp(value,"checked")?SendMode::Checked:SendMode::ChooseEachTime;
        g_free(value);
    }
    if (char* value = g_key_file_get_string(file, "general", "receive_dir", nullptr)) {
        if (*value) settings.receiveDir = value;
        g_free(value);
    }
    if (char* value = g_key_file_get_string(file, "general", "hotkey", nullptr)) {
        if (*value && !parseAccelerator(value).empty()) settings.hotkey = value;
        g_free(value);
    }
    return settings;
}

PeerKeys loadAccountSelection(const string& identity){
    if(!validPeerKey(identity))return {};
    GKeyFile* file=g_key_file_new();Finally free{[&]{g_key_file_free(file);}};
    if(!g_key_file_load_from_file(file,configFile().c_str(),G_KEY_FILE_NONE,nullptr))return {};
    char* value=g_key_file_get_string(file,"recipients",identity.c_str(),nullptr);
    if(!value)return {};
    Finally destroy{[&]{g_free(value);}};return parsePeerKeys(value);
}
namespace {
string receiptDirectory(const string& identity){
    require(validPeerKey(identity));return configFile()+".inbox-"+identity;
}
}
vector<std::pair<string,string>> pendingReceipts(const string& identity){
    auto path=receiptDirectory(identity);GError* error=nullptr;
    GDir* dir=g_dir_open(path.c_str(),0,&error);
    if(!dir){bool missing=g_error_matches(error,G_FILE_ERROR,G_FILE_ERROR_NOENT);g_clear_error(&error);require(missing);return {};}
    Finally close{[&]{g_dir_close(dir);}};vector<std::pair<string,string>> out;
    while(const char* name=g_dir_read_name(dir)){
        if(!validInboxID(name))continue;
        auto file=path+"/"+name;char* raw=nullptr;gsize length=0;
        if(!g_file_get_contents(file.c_str(),&raw,&length,nullptr)){out.emplace_back(name,string{});continue;}
        Finally free{[&]{g_free(raw);}};
        out.emplace_back(name,length<=1024*1024?string(raw,length):string{});
    }
    return out;
}
void saveReceipt(const string& identity,const string& id,const string& data){
    require(validInboxID(id)&&data.size()<=1024*1024);
    auto dir=receiptDirectory(identity),path=dir+"/"+id;
    if(data.empty()){
        if(g_unlink(path.c_str())!=0){require(errno==ENOENT);return;}
        Fd fd(::open(dir.c_str(),O_DIRECTORY|O_RDONLY|O_CLOEXEC|O_NOFOLLOW));require(fd&&::fsync(fd.get())==0);return;
    }
    require(data.starts_with(id+"\n")&&g_mkdir_with_parents(dir.c_str(),0700)==0);
    require(g_file_set_contents_full(path.c_str(),data.data(),data.size(),
        GFileSetContentsFlags(G_FILE_SET_CONTENTS_CONSISTENT|G_FILE_SET_CONTENTS_DURABLE),0600,nullptr));
    // A newly created account journal directory must also be durable.
    char* parent=g_path_get_dirname(dir.c_str());Finally free{[&]{g_free(parent);}};
    Fd fd(::open(parent,O_DIRECTORY|O_RDONLY|O_CLOEXEC));require(fd&&::fsync(fd.get())==0);
}
void saveSettings(const Settings& settings) {
    char* directory = g_path_get_dirname(configFile().c_str());
    g_mkdir_with_parents(directory, 0700);
    g_free(directory);
    GKeyFile* file = g_key_file_new();
    Finally free{[&] { g_key_file_free(file); }};
    // Preserve selections for other accounts instead of rewriting the store.
    g_key_file_load_from_file(file,configFile().c_str(),G_KEY_FILE_NONE,nullptr);
    if(validPeerKey(settings.selectionIdentity))
        g_key_file_set_string(file,"recipients",settings.selectionIdentity.c_str(),serializePeerKeys(settings.selectedPeers).c_str());
    g_key_file_set_string(file,"general","send_mode",settings.sendMode==SendMode::Checked?"checked":"choose_each_time");
    g_key_file_set_string(file, "general", "receive_dir", settings.receiveDir.c_str());
    g_key_file_set_string(file, "general", "hotkey", settings.hotkey.c_str());
    GError* error = nullptr;
    if (!g_key_file_save_to_file(file, configFile().c_str(), &error)) {
        string why = error ? error->message : tr("无法保存设置。", "Cannot save settings.");
        g_clear_error(&error);
        throw Error{std::move(why)};
    }
    g_chmod(configFile().c_str(), 0600);
}

bool autostartEnabled() {
    char* path = g_build_filename(g_get_user_config_dir(), "autostart", "tailnova.desktop", nullptr);
    bool exists = g_file_test(path, G_FILE_TEST_IS_REGULAR);
    g_free(path);
    return exists;
}

void setAutostart(bool enabled) {
    char* path = g_build_filename(g_get_user_config_dir(), "autostart", "tailnova.desktop", nullptr);
    Finally freePath{[&] { g_free(path); }};
    if (!enabled) {
        require(g_unlink(path) == 0 || errno == ENOENT,
                tr("无法关闭自动启动。", "Cannot disable autostart."));
        return;
    }
    char* directory = g_path_get_dirname(path);
    g_mkdir_with_parents(directory, 0700);
    g_free(directory);
    string executable;
    if (const char* override = g_getenv("TAILNOVA_EXEC"); override && *override) {
        executable = override;
    } else {
        char* self = g_file_read_link("/proc/self/exe", nullptr);
        executable = self ? self : "";
        g_free(self);
        require(!executable.empty(), tr("无法确定程序路径。", "Cannot determine the executable path."));
        executable = desktopExecQuote(executable);
    }
    string content = "[Desktop Entry]\n"
                     "Type=Application\n"
                     "Name=TailNova\n"
                     "Comment=Tailscale clipboard and Taildrop companion\n"
                     "Exec=" + executable + " --background\n"
                     "Icon=tailnova\n"
                     "Terminal=false\n"
                     "X-GNOME-Autostart-enabled=true\n"
                     "X-GNOME-Autostart-Delay=2\n";
    GError* error = nullptr;
    require(g_file_set_contents(path, content.data(), gssize(content.size()), &error),
            error ? error->message : tr("无法写入自动启动文件。", "Cannot write the autostart file."));
    g_clear_error(&error);
}

string parseAccelerator(const string& accelerator) {
    unsigned modifiers;
    string key;
    if (!parseAcceleratorParts(accelerator, modifiers, key)) return {};
    string xkb = xkbKeyName(key);
    if (xkb.empty() || xkb.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_") !=
                          string::npos)
        return {};
    string result;
    if (modifiers & Shortcut::Ctrl) result += "CTRL+";
    if (modifiers & Shortcut::Shift) result += "SHIFT+";
    if (modifiers & Shortcut::Alt) result += "ALT+";
    if (modifiers & Shortcut::Super) result += "LOGO+";
    return result + xkb;
}

string acceleratorLabel(const string& accelerator) {
    unsigned modifiers;
    string key;
    if (!parseAcceleratorParts(accelerator, modifiers, key)) return accelerator;
    key = xkbKeyName(key);
    return Shortcut{modifiers, key}.label();
}
} // namespace tn
