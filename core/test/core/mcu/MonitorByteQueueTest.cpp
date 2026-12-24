// SPDX-License-Identifier: GPL-3.0-or-later
#include "lasecsimul/MonitorByteQueue.hpp"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <thread>
using lasecsimul::MonitorByteQueue;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
namespace {
uint8_t value(uint64_t n){return uint8_t((n*37+(n>>8)*13)^0xa6);}
template<class F>void refused(F f){bool caught=false;try{f();}catch(const std::exception&){caught=true;}CHECK(caught);}
struct Faults {
    enum Op {None,Open,Seek,Read,Write,Flush};
    Op op=None;unsigned calls=0,skip=0;int live=0,peak=0;
    size_t readChunk=SIZE_MAX,writeChunk=SIZE_MAX;
    MonitorByteQueue::FileOps base=MonitorByteQueue::defaultFileOps();
    bool fail(Op which){if(op!=which)return false;if(calls++<skip)return false;errno=EIO;return true;}
    void arm(Op which,unsigned after=0){op=which;skip=after;calls=0;}
    void disarm(){op=None;}
    MonitorByteQueue::FileOps operations(){
        return {this,
            [](void* p)->std::FILE*{auto& s=*static_cast<Faults*>(p);if(s.fail(Open))return nullptr;auto* f=s.base.open(s.base.context);if(f){++s.live;s.peak=std::max(s.peak,s.live);}return f;},
            [](void* p,std::FILE* f,uint64_t n){auto& s=*static_cast<Faults*>(p);return !s.fail(Seek) && s.base.seek(s.base.context,f,n);},
            [](void* p,std::FILE* f,uint8_t* d,size_t n){auto& s=*static_cast<Faults*>(p);return s.fail(Read)?size_t(0):s.base.read(s.base.context,f,d,std::min(n,s.readChunk));},
            [](void* p,std::FILE* f,const uint8_t* d,size_t n){auto& s=*static_cast<Faults*>(p);return s.fail(Write)?size_t(0):s.base.write(s.base.context,f,d,std::min(n,s.writeChunk));},
            [](void* p,std::FILE* f){auto& s=*static_cast<Faults*>(p);return !s.fail(Flush) && s.base.flush(s.base.context,f);},
            [](void* p,std::FILE* f)noexcept{auto& s=*static_cast<Faults*>(p);--s.live;s.base.close(s.base.context,f);}};
    }
};
void fill(MonitorByteQueue& q,uint64_t first,uint64_t count){for(uint64_t i=0;i<count;++i)q.push(value(first+i));}
void drain(MonitorByteQueue& q,uint64_t first,uint64_t count){
    for(uint64_t i=0;i<count;++i){uint8_t byte=0;CHECK(q.pop(byte) && byte==value(first+i));}
}
}
int main(int argc,char** argv){try{
    if(argc==3 && std::string(argv[1])=="--hold"){
        MonitorByteQueue q;fill(q,0,16385);CHECK(q.fileOpen());
        {std::ofstream ready(argv[2]);ready<<"ready\n";CHECK(ready.good());}
        for(;;)std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    CHECK(argc==1);static_assert(sizeof(MonitorByteQueue)<5*MonitorByteQueue::pageBytes);
    {
        MonitorByteQueue q;uint8_t byte=0x55;CHECK(!q.pop(byte) && byte==0x55 && !q.fileOpen());
        for(unsigned i=0;i<10000;++i){q.push(value(i));CHECK(q.pop(byte) && byte==value(i));}
        CHECK(!q.spills() && !q.fileOpen());refused([&]{q.reserve(MonitorByteQueue::pageBytes+1);});
        q.beginDrain();refused([&]{q.beginDrain();});refused([&]{q.push(1);});q.rollbackDrain();
        refused([&]{q.commitDrain();});q.clear();
    }
    uint64_t longSpills=0;
    {
        Faults io;MonitorByteQueue q(io.operations());constexpr uint64_t count=17000000;
        fill(q,0,count);CHECK(q.size()==count && q.fileOpen() && q.spills()>2000);longSpills=q.spills();
        drain(q,0,count);CHECK(!q.size() && !q.fileOpen() && io.live==0 && io.peak==1);
    }
    for(const auto op:{Faults::Open,Faults::Seek,Faults::Write,Faults::Flush}){
        Faults io;
        {MonitorByteQueue q(io.operations());fill(q,0,8192);io.arm(op);
            refused([&]{q.push(0x55);});CHECK(q.size()==8192 && q.spills()==0);io.disarm();
            q.push(value(8192));CHECK(q.size()==8193);drain(q,0,8193);CHECK(!q.size() && !q.fileOpen());}
        CHECK(io.live==0);
    }
    {
        Faults io;io.writeChunk=3;io.readChunk=5;MonitorByteQueue q(io.operations());
        fill(q,0,8192);io.arm(Faults::Write,1);refused([&]{q.push(value(8192));});CHECK(q.size()==8192);
        io.disarm();fill(q,8192,17000);drain(q,0,25192);CHECK(!q.size() && io.live==0);
    }
    for(const auto op:{Faults::Seek,Faults::Read}){
        Faults io;MonitorByteQueue q(io.operations());fill(q,0,24583);
        q.beginDrain();drain(q,0,8192);io.arm(op);uint8_t byte=0x55;
        refused([&]{q.pop(byte);});CHECK(byte==0x55);q.rollbackDrain();CHECK(q.size()==24583);
        io.disarm();q.beginDrain();drain(q,0,100);q.commitDrain();CHECK(q.size()==24483);
        q.beginDrain();drain(q,100,9000);q.rollbackDrain();CHECK(q.size()==24483);
        drain(q,100,24483);CHECK(io.live==0 && !q.fileOpen());
    }
    {
        // Partial reads must not publish a partial page or mutate its cursor.
        Faults io;io.readChunk=3;MonitorByteQueue q(io.operations());fill(q,0,20000);
        io.arm(Faults::Read,1);uint8_t byte=0x55;refused([&]{q.pop(byte);});CHECK(byte==0x55 && q.size()==20000);
        io.disarm();drain(q,0,20000);CHECK(io.live==0);
    }
    for(const auto op:{Faults::Open,Faults::Seek,Faults::Read,Faults::Write,Faults::Flush}){
        Faults io;MonitorByteQueue q(io.operations());constexpr uint64_t count=3*1024*1024,consumed=2*1024*1024;
        fill(q,0,count);drain(q,0,consumed);CHECK(q.size()==count-consumed);
        io.arm(op);refused([&]{q.push(value(count));});CHECK(q.size()==count-consumed && q.compactions()==0);
        io.disarm();q.push(value(count));CHECK(q.compactions()==1 && q.fileExtent()<=count-consumed);
        drain(q,consumed,count-consumed+1);CHECK(!q.size() && io.live==0 && io.peak<=2);
    }
    {
        Faults io;{MonitorByteQueue q(io.operations());fill(q,0,100000);q.beginDrain();drain(q,0,99990);q.clear();CHECK(!q.size() && io.live==0);q.push(42);uint8_t byte=0;CHECK(q.pop(byte) && byte==42);}
        CHECK(io.live==0);
    }
    std::cout<<"MONITOR QUEUE long=17000000 sizeof="<<sizeof(MonitorByteQueue)<<" payloadLimit="<<MonitorByteQueue::payloadMemoryBytes
        <<" spills="<<longSpills<<" faults=create,seek,write,flush,read compaction=atomic drain=rollback shortIO=exact cleanup=closed\n";
    return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
