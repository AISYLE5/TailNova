// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"
#include <bcrypt.h>

namespace tb {
struct Key {
    BCRYPT_KEY_HANDLE h=nullptr;
    Key()=default;
    Key(const Key&)=delete;
    ~Key() { if (h) BCryptDestroyKey(h); }
};
struct Rsa {
    Key key;
    Rsa();
    string modulus() const;
    string unwrap(string wrapped) const;
};
struct Packet {
    string id, from, to, header, content, dataId;
    Clock time;
    enum Kind { Ask, Reply, Data } kind;
    Packet(const string& raw,const string& expected);
    string open(const string& secret) const;
};
Clock now();
bool fresh(Clock time,Clock last,Clock reference);
string randomBytes(int);
string newId();
string decode(const string&);
string base64(const string&);
string header(const string& id,const string& from,const string& to);
string wrap(const string& modulus,const string& secret);
string seal(const string& header,const string& secret,const string& text);
}
