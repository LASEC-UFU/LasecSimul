// SPDX-License-Identifier: GPL-3.0-or-later
#include "lasecsimul/MonitorByteQueue.hpp"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <limits>
#include <stdexcept>
#include <string>
#include <system_error>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#else
#include <sys/types.h>
#endif

namespace lasecsimul {
namespace {
std::FILE* temporary(void*) {
#ifdef _WIN32
    // CRT tmpfile[_s] uses the drive root. Use the user's UTF-16 temporary
    // directory, exclusive creation and OS deletion on handle close instead.
    const DWORD needed=GetTempPathW(0,nullptr);
    if(!needed || needed>32768){errno=EINVAL;return nullptr;}
    std::wstring directory(needed,L'\0');
    const DWORD length=GetTempPathW(needed,directory.data());
    if(!length || length>=needed){errno=EINVAL;return nullptr;}
    directory.resize(length);
    static std::atomic<uint64_t> next{0};
    for(unsigned attempt=0;attempt<128;++attempt){
        const auto path=directory+L"lasecsimul-monitor-"+std::to_wstring(GetCurrentProcessId())+L"-"+
            std::to_wstring(GetTickCount64())+L"-"+std::to_wstring(next.fetch_add(1,std::memory_order_relaxed))+L".tmp";
        const HANDLE handle=CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,CREATE_NEW,
            FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr);
        if(handle==INVALID_HANDLE_VALUE){
            const auto error=GetLastError();
            if(error==ERROR_FILE_EXISTS || error==ERROR_ALREADY_EXISTS)continue;
            errno=error==ERROR_DISK_FULL?ENOSPC:error==ERROR_ACCESS_DENIED?EACCES:EIO;return nullptr;
        }
        const int descriptor=_open_osfhandle(reinterpret_cast<intptr_t>(handle),_O_RDWR|_O_BINARY);
        if(descriptor<0){CloseHandle(handle);return nullptr;}
        auto* file=_fdopen(descriptor,"w+b");
        if(!file)_close(descriptor);
        return file; // FILE now owns both CRT descriptor and Win32 handle.
    }
    errno=EEXIST;return nullptr;
#else
    return std::tmpfile();
#endif
}
bool position(void*,std::FILE* file,uint64_t offset){
    std::clearerr(file);
#ifdef _WIN32
    if(offset>uint64_t(std::numeric_limits<int64_t>::max())){errno=ERANGE;return false;}
    return _fseeki64(file,static_cast<int64_t>(offset),SEEK_SET)==0;
#else
    if(offset>uint64_t(std::numeric_limits<off_t>::max())){errno=ERANGE;return false;}
    return fseeko(file,static_cast<off_t>(offset),SEEK_SET)==0;
#endif
}
size_t readFile(void*,std::FILE* file,uint8_t* data,size_t size){return std::fread(data,1,size,file);}
size_t writeFile(void*,std::FILE* file,const uint8_t* data,size_t size){return std::fwrite(data,1,size,file);}
bool flushFile(void*,std::FILE* file){return std::fflush(file)==0;}
void closeFile(void*,std::FILE* file)noexcept{std::fclose(file);}
}
MonitorByteQueue::FileOps MonitorByteQueue::defaultFileOps()noexcept{
    return {nullptr,temporary,position,readFile,writeFile,flushFile,closeFile};
}
MonitorByteQueue::MonitorByteQueue(FileOps operations):m_ops(operations){
    if(!m_ops.open || !m_ops.seek || !m_ops.read || !m_ops.write || !m_ops.flush || !m_ops.close)
        throw std::invalid_argument("incomplete monitor file operations");
}
MonitorByteQueue::~MonitorByteQueue(){clear();}
void MonitorByteQueue::fail(const char* operation){
    const auto error=errno?errno:EIO;
    throw std::runtime_error(std::string("monitor storage ")+operation+" failed; queued bytes retained: "+std::error_code(error,std::generic_category()).message());
}
void MonitorByteQueue::seek(std::FILE* file,uint64_t offset){if(!m_ops.seek(m_ops.context,file,offset))fail("seek");}
void MonitorByteQueue::read(std::FILE* file,uint8_t* data,size_t size){
    while(size){const auto got=m_ops.read(m_ops.context,file,data,size);if(!got || got>size)fail("read");data+=got;size-=got;}
}
void MonitorByteQueue::write(std::FILE* file,const uint8_t* data,size_t size){
    while(size){const auto sent=m_ops.write(m_ops.context,file,data,size);if(!sent || sent>size)fail("write");data+=sent;size-=sent;}
}
void MonitorByteQueue::compact(){
    if(m_diskBegin<compactThreshold || m_diskBegin<m_diskEnd-m_diskBegin)return;
    auto* replacement=m_ops.open(m_ops.context);if(!replacement)fail("create during compaction");
    const uint64_t remaining=m_diskEnd-m_diskBegin;
    try{
        seek(m_file,m_diskBegin);
        for(uint64_t copied=0;copied<remaining;){
            const auto chunk=size_t(std::min<uint64_t>(pageBytes,remaining-copied));
            read(m_file,m_scratch.data(),chunk);write(replacement,m_scratch.data(),chunk);copied+=chunk;
        }
        if(!m_ops.flush(m_ops.context,replacement))fail("flush during compaction");
    }catch(...){m_ops.close(m_ops.context,replacement);throw;}
    m_ops.close(m_ops.context,m_file);m_file=replacement;m_diskBegin=0;m_diskEnd=remaining;++m_compactions;
}
void MonitorByteQueue::reserve(size_t additional){
    if(m_draining)throw std::logic_error("monitor producer entered an active drain");
    if(additional>pageBytes || additional>UINT64_MAX-m_size)throw std::length_error("monitor queue capacity exceeded");
    if(additional<=pageBytes-m_tailCount)return;
    if(!m_file){m_file=m_ops.open(m_ops.context);if(!m_file)fail("create");}
    compact();
    if(m_tailCount>uint64_t(std::numeric_limits<int64_t>::max())-m_diskEnd)throw std::length_error("monitor file offset exceeded");
    for(size_t i=0;i<m_tailCount;++i)m_scratch[i]=m_tail[(m_tailStart+i)%pageBytes];
    seek(m_file,m_diskEnd);write(m_file,m_scratch.data(),m_tailCount);
    if(!m_ops.flush(m_ops.context,m_file))fail("flush");
    m_diskEnd+=m_tailCount;m_tailStart=m_tailCount=0;++m_spills;
}
void MonitorByteQueue::push(uint8_t value){
    reserve(1);m_tail[(m_tailStart+m_tailCount)%pageBytes]=value;++m_tailCount;++m_size;
}
void MonitorByteQueue::releaseEmptyFile()noexcept{
    if(!m_draining && m_file && m_diskBegin==m_diskEnd){m_ops.close(m_ops.context,m_file);m_file=nullptr;m_diskBegin=m_diskEnd=0;}
}
void MonitorByteQueue::loadHead(){
    const auto count=size_t(std::min<uint64_t>(pageBytes,m_diskEnd-m_diskBegin));
    seek(m_file,m_diskBegin);read(m_file,m_head.data(),count);
    m_diskBegin+=count;m_headStart=0;m_headCount=count;
}
bool MonitorByteQueue::pop(uint8_t& value){
    if(!m_size)return false;
    if(!m_headCount && m_diskBegin<m_diskEnd)loadHead();
    if(m_headCount){value=m_head[m_headStart++];--m_headCount;}
    else{value=m_tail[m_tailStart];m_tailStart=(m_tailStart+1)%pageBytes;--m_tailCount;}
    --m_size;releaseEmptyFile();return true;
}
void MonitorByteQueue::beginDrain(){
    if(m_draining)throw std::logic_error("nested monitor drain");
    m_saved={m_tailStart,m_tailCount,m_headStart,m_headCount,m_size,m_diskBegin};
    m_savedHead=m_head;m_draining=true;
}
void MonitorByteQueue::commitDrain(){
    if(!m_draining)throw std::logic_error("monitor drain is not active");
    m_draining=false;releaseEmptyFile();
}
void MonitorByteQueue::rollbackDrain()noexcept{
    if(!m_draining)return;
    m_tailStart=m_saved.tailStart;m_tailCount=m_saved.tailCount;m_headStart=m_saved.headStart;m_headCount=m_saved.headCount;
    m_size=m_saved.size;m_diskBegin=m_saved.diskBegin;m_head=m_savedHead;m_draining=false;
}
void MonitorByteQueue::clear()noexcept{
    if(m_file)m_ops.close(m_ops.context,m_file);
    m_file=nullptr;m_tailStart=m_tailCount=m_headStart=m_headCount=0;m_size=m_diskBegin=m_diskEnd=0;
    m_spills=m_compactions=0;m_draining=false;
}
}
