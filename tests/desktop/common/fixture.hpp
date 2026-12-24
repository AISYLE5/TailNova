// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "../../../desktop/common/files.hpp"
#include <filesystem>
#include <fstream>
#include <thread>

namespace tn::test {
template<class F> inline void rejects(F&& action){
    try{action();}catch(const Error&){return;}
    throw Error{};
}
inline constexpr auto folderName=TN_TEXT("测试目录");
inline constexpr auto transferName=TN_TEXT("test & 文本.txt");
inline NativeString path(const NativeString& root,const NativeString& name){
    return (std::filesystem::path(root)/name).native();
}
inline string readFixtureFile(const NativeString& file,size_t limit=16*1024*1024){
    std::ifstream in(std::filesystem::path(file),std::ios::binary|std::ios::ate);
    require(bool(in));auto n=in.tellg();require(n>=0&&uint64_t(n)<=limit);
    string bytes(size_t(n),0);in.seekg(0);if(n)in.read(bytes.data(),std::streamsize(n));
    require(bool(in));return bytes;
}
inline void writeFixtureFile(const NativeString& file,string_view data){
    std::ofstream out(std::filesystem::path(file),std::ios::binary|std::ios::trunc);
    require(bool(out));out.write(data.data(),std::streamsize(data.size()));out.close();require(bool(out));
}
template<class Check> inline bool waitUntil(Check check,unsigned milliseconds){
    auto until=std::chrono::steady_clock::now()+std::chrono::milliseconds(milliseconds);
    do{if(check())return true;std::this_thread::sleep_for(std::chrono::milliseconds(20));}
    while(std::chrono::steady_clock::now()<until);return check();
}
inline bool waitFile(const NativeString& file,unsigned milliseconds){
    return waitUntil([&]{return std::filesystem::exists(file);},milliseconds);
}
// Keep each platform's real OutputPipe adapter under test, share the fixture
// tree and semantic assertions, independently decode the ZIP in fixture.py.
template<class WriteArchive> inline void testAdaptiveArchive(const NativeString& root,WriteArchive write){
    auto dir=path(root,folderName);
    writeFixtureFile(path(dir,TN_TEXT("repeated.txt")),string(128*1024,'x'));
    writeFixtureFile(path(dir,TN_TEXT("already.zip")),string(64*1024,'z'));
    Folder folder(dir);require(folder.name==NativeString(folderName)+TN_TEXT(".zip"));
    auto output=path(root,TN_TEXT("sample.zip"));write(folder,output);
    require(readFixtureFile(output).starts_with("PK\x03\x04"));
}
inline void completed(const std::shared_ptr<SendProgress>& task,size_t count){
    auto state=task->snapshot();require(state.phase==SendPhase::Complete&&state.confirmed==count);
}
inline void cancelled(const std::shared_ptr<SendProgress>& task){require(task->snapshot().phase==SendPhase::Cancelled);}
} // namespace tn::test
