// SPDX-License-Identifier: GPL-3.0-or-later
#include "lasecsimul/MonitorByteQueue.hpp"
#include "mcu/McuComponent.hpp"
#include "session/SimulationSession.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include <array>
#include <cerrno>
#include <iostream>
#include <thread>
using namespace lasecsimul;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
namespace {
struct State {
    MonitorByteQueue::FileOps base=MonitorByteQueue::defaultFileOps();
    bool fail=false;unsigned reads=0;
    MonitorByteQueue tx,rx;
    State():tx(operations()){}
    MonitorByteQueue::FileOps operations(){
        auto result=base;result.context=this;
        result.read=[](void* p,std::FILE* file,uint8_t* bytes,size_t count){
            auto& s=*static_cast<State*>(p);if(s.fail && s.reads++==1){errno=EIO;return size_t(0);}
            return s.base.read(s.base.context,file,bytes,count);
        };return result;
    }
};
class Module final:public QemuModule {
    std::shared_ptr<State> s;
public:
    explicit Module(std::shared_ptr<State> value):QemuModule(ModuleKind::Usart,0,0x40000000,0x400001ff),s(std::move(value)){}
    uint64_t readRegister(uint64_t)override{return 0;}
    void writeRegister(uint64_t,uint64_t)override{}
    bool drainMonitorByte(bool tx,uint8_t& byte)override{return (tx?s->tx:s->rx).pop(byte);}
    void beginMonitorDrain(bool tx)override{(tx?s->tx:s->rx).beginDrain();}
    void endMonitorDrain(bool tx,bool commit)override{auto& q=tx?s->tx:s->rx;if(commit)q.commitDrain();else q.rollbackDrain();}
};
class Adapter final:public IMcuAdapter {
    std::shared_ptr<State> state;
    const std::array<MemoryRegion,1> regions{{{0x40000000,0x400001ff,ModuleKind::Usart,0}}};
public:
    explicit Adapter(std::shared_ptr<State> value):state(std::move(value)){}
    const char* chipId()const override{return "monitor-storage-fixture";}
    QemuLaunchSpec buildLaunchArgs(std::string_view)const override{return {};}
    std::span<const MemoryRegion> memoryRegions()const override{return regions;}
    std::span<const PinMapping> pinMap()const override{return {};}
    std::vector<std::unique_ptr<QemuModule>> createModules()const override{
        std::vector<std::unique_ptr<QemuModule>> result;result.push_back(std::make_unique<Module>(state));return result;
    }
};
}
int main(){try{
    plugins::GlobalPluginCache cache;session::SimulationSession session(cache);auto data=std::make_shared<State>();mcu::McuComponent* mcu=nullptr;
    session.components().registerFactory("fixture",[&](const registry::ComponentParams&){
        auto component=std::make_unique<mcu::McuComponent>(std::make_unique<Adapter>(data),session.scheduler());mcu=component.get();return component;
    });
    const auto chip=session.addComponent("fixture",{});constexpr unsigned count=25000;std::string expected;const char* hex="0123456789abcdef";
    for(unsigned i=0;i<count;++i){const auto byte=uint8_t(i*37+(i>>8));data->tx.push(byte);data->rx.push(byte);expected+=hex[byte>>4];expected+=hex[byte&15];}
    data->fail=true;bool failed=false;
    try{session.propertyValueOf(chip,"uart0_tx_monitor_hex");}catch(const std::exception& error){failed=std::string(error.what()).find("monitor storage read failed")!=std::string::npos;}
    CHECK(failed && data->tx.size()==count && data->rx.size()==count);
    data->fail=false;
    const auto tx=session.propertyValueOf(chip,"uart0_tx_monitor_hex"),rx=session.propertyValueOf(chip,"uart0_rx_monitor_hex");
    CHECK(tx && rx && std::get<std::string>(*tx)==expected && std::get<std::string>(*rx)==expected && !data->tx.size() && !data->rx.size());
    CHECK(std::get<std::string>(*session.propertyValueOf(chip,"uart0_tx_monitor_hex")).empty());
    std::function<PropertyValue()> counter;
    for(auto& property:mcu->propertyDescriptors())if(property.name=="uart0_tx_monitor_dropped_count")counter=property.get;
    CHECK(counter);std::atomic<bool> wrong{false};
    auto reader=[&]{for(unsigned i=0;i<20000;++i)if(std::get<double>(counter())!=0)wrong=true;};
    std::thread first(reader),second(reader);first.join();second.join();CHECK(!wrong);
    session.shutdown();std::cout<<"CORE MONITOR STORAGE tx=25000 rx=25000 read-failure=prefix-rolled-back retry=exact duplicates=0 counter-readers=2\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
