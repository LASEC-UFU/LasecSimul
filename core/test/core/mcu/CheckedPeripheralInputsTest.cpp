// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedStm32DmaAdapter.hpp"
#include "mcu/lqemu/CheckedPeripheralAccess.hpp"
#include "mcu/lqemu/CheckedAcceptedInputs.hpp"
#include "mcu/lqemu/CheckedClockSource.hpp"
#include "mcu/lqemu/CheckedIrqSource.hpp"
#include "mcu/lqemu/CheckedMemorySource.hpp"
#include "mcu/lqemu/CheckedTimedModule.hpp"
#include "mcu/lqemu/CheckedSubwordModule.hpp"
#include "mcu/lqemu/CheckedCpuSession.hpp"
#include "mcu/McuComponent.hpp"
#include "mcu/CheckedMemoryStorage.hpp"
#include "mcu/CheckedFirmwareLoader.hpp"
#include <algorithm>
#include "session/SimulationSession.hpp"
#include "plugins/GlobalPluginCache.hpp"
#include <array>
#include <chrono>
#include <cstring>
#include <fstream>
#include <future>
#include <iostream>
#include <thread>
using namespace lasecsimul;
using namespace lasecsimul::mcu::lqemu;
using namespace lasecsimul::simulation;
#define CHECK(x) do{if(!(x))throw std::runtime_error("peripheral fixture line "+std::to_string(__LINE__)+": " #x);}while(0)
static void put(std::vector<uint8_t>& bytes,size_t at,uint32_t value){for(unsigned i=0;i<4;++i)bytes.at(at+i)=uint8_t(value>>(8*i));}
static std::vector<uint8_t> descriptor(const wchar_t* path){std::ifstream f(std::filesystem::path(path),std::ios::binary);CHECK(f.good());return {std::istreambuf_iterator<char>(f),{}};}

struct Fixture {
    Scheduler scheduler{1,[]{return false;}};
    InputDomain::Producer input=scheduler.registerInputProducer(InputDomain::Kind::AcceptedInputs);
    InputDomain::Producer cpu=scheduler.registerInputProducer(InputDomain::Kind::NativeCpu);
    InputDomain::Producer memory=scheduler.registerInputProducer(InputDomain::Kind::BorrowedMemory);
    InputDomain::Producer settle=scheduler.registerInputProducer(InputDomain::Kind::Settle);
    std::unique_ptr<IMcuAdapter> adapter;
    std::vector<std::unique_ptr<QemuModule>> modules;
    CheckedPeripheralAccess* access;CheckedAcceptedInputs* accepted;CheckedClockSource* clock;CheckedIrqSource* irq;CheckedMemorySource* bus;
    uint64_t preparedToken=0;
    uint64_t mutations=0;
    explicit Fixture(const std::vector<uint8_t>& chip):adapter(makeCheckedStm32DmaAdapter(chip)),modules(adapter->createModules()),
        access(dynamic_cast<CheckedPeripheralAccess*>(adapter.get())),accepted(dynamic_cast<CheckedAcceptedInputs*>(adapter.get())),
        clock(dynamic_cast<CheckedClockSource*>(adapter.get())),irq(dynamic_cast<CheckedIrqSource*>(adapter.get())),bus(dynamic_cast<CheckedMemorySource*>(adapter.get())){
        CHECK(access && accepted && clock && irq && bus);clock->startClock(0);
        CHECK(access->bindCheckedPeripheralAccess(scheduler.acceptedAccessView(),[this]{++mutations;return input.invalidate();}));
        auto& rcc=find(ModuleKind::Reset,0);rcc.writeRegisterAt(rcc.memStart()+0x40,1,0);
        const auto plan=clock->prepareClock(0);CHECK(plan);clock->finishClock(plan->token,true);
        auto& timer=find(ModuleKind::Timer,2);timer.writeRegisterAt(timer.memStart()+0x28,0,0);
        timer.writeRegisterAt(timer.memStart()+0x2c,159,0);timer.writeRegisterAt(timer.memStart()+0x0c,1,0);timer.writeRegisterAt(timer.memStart(),1,0);
        sync(0);CHECK(access->checkedPeripheralDeadline(0)==10000);
        scheduler.setAcceptedInputsCallback([](uint64_t){});
        scheduler.setSpeculationInputsCallback([this](uint64_t at){
            CHECK(input.invalidate());const auto peripheralDue=access->checkedPeripheralDeadline(at);
            const auto inputDue=accepted->acceptedInputsStableUntil(at);
            if(peripheralDue && inputDue)CHECK(input.publish(at,std::min(*peripheralDue,*inputDue)));
        });
    }
    ~Fixture(){try{access->releaseCheckedPeripheralAccess();}catch(...) {}}
    QemuModule& find(ModuleKind kind,uint32_t index){for(auto& p:modules)if(p->kind()==kind && p->index()==index)return *p;throw std::runtime_error("fixture module missing kind="+std::to_string(static_cast<int>(kind))+" index="+std::to_string(index));}
    void sync(uint64_t at){(void)accepted->acceptInputs(at);(void)irq->sampleCheckedIrqs(at);}
    uint64_t rd(ModuleKind kind,uint32_t index,uint32_t offset,uint64_t at){auto& m=find(kind,index);auto* timed=dynamic_cast<CheckedTimedModule*>(&m);return timed?timed->readCheckedAt(m.memStart()+offset,at):m.readRegister(m.memStart()+offset);}
    std::array<uint64_t,12> state(uint64_t at){return {rd(ModuleKind::Gpio,0,0x14,at),rd(ModuleKind::Gpio,0,0x10,at),rd(ModuleKind::Reset,0,0,at),
        rd(ModuleKind::Reset,0,0x40,at),rd(ModuleKind::Timer,2,0,at),rd(ModuleKind::Timer,2,0x24,at),rd(ModuleKind::Timer,2,0x10,at),
        rd(ModuleKind::Usart,2,0x0c,at),rd(ModuleKind::Usart,2,0x08,at),rd(ModuleKind::Dma,1,0x10,at),rd(ModuleKind::Dma,1,0x14,at),rd(ModuleKind::Flash,0,0,at)};}
};

static void raw(const std::vector<uint8_t>& chip){
    struct Action {const char* name;std::function<void(Fixture&)> call;unsigned dirty=0;};
    const Action actions[]={
        {"gpio-write",[](Fixture& f){auto& m=f.find(ModuleKind::Gpio,0);m.writeRegister(m.memStart()+0x14,1);}},
        {"gpio-reset",[](Fixture& f){f.find(ModuleKind::Gpio,0).reset();}},
        {"gpio-input",[](Fixture& f){f.find(ModuleKind::Gpio,0).setInputLevel(0,true);}},
        {"exti-write",[](Fixture& f){auto& m=f.find(ModuleKind::IoMux,1);m.writeRegister(m.memStart(),1);}},
        {"rcc-reset",[](Fixture& f){f.find(ModuleKind::Reset,0).reset();}},
        {"rcc-write",[](Fixture& f){auto& m=f.find(ModuleKind::Reset,0);m.writeRegisterAt(m.memStart(),0x10001,0);}},
        {"rcc-wakeup",[](Fixture& f){f.find(ModuleKind::Reset,0).onWakeup(1000);}},
        {"flash-write",[](Fixture& f){auto& m=f.find(ModuleKind::Flash,0);m.writeRegisterAt(m.memStart(),1,0);}},
        {"flash-reset",[](Fixture& f){f.find(ModuleKind::Flash,0).reset();}},
        {"flash-subword",[](Fixture& f){auto& m=f.find(ModuleKind::Flash,0);dynamic_cast<CheckedSubwordModule&>(m).writeCheckedWidth(m.memStart(),1,1,0);}},
        {"timer-reset",[](Fixture& f){f.find(ModuleKind::Timer,2).reset();}},
        {"timer-read",[](Fixture& f){(void)f.rd(ModuleKind::Timer,2,0x24,1000);}},
        {"timer-write",[](Fixture& f){auto& m=f.find(ModuleKind::Timer,2);m.writeRegisterAt(m.memStart(),0,0);}},
        {"timer-wakeup",[](Fixture& f){f.find(ModuleKind::Timer,2).onWakeup(1000);}},
        {"usart-reset",[](Fixture& f){f.find(ModuleKind::Usart,2).reset();}},
        {"usart-read",[](Fixture& f){(void)f.rd(ModuleKind::Usart,2,4,1000);}},
        {"usart-write",[](Fixture& f){auto& m=f.find(ModuleKind::Usart,2);m.writeRegisterAt(m.memStart()+0x0c,0x2000,0);}},
        {"usart-wakeup",[](Fixture& f){f.find(ModuleKind::Usart,2).onWakeup(1000);}},
        {"dma-reset",[](Fixture& f){f.find(ModuleKind::Dma,1).reset();}},
        {"dma-read",[](Fixture& f){(void)f.rd(ModuleKind::Dma,1,0x14,1000);}},
        {"dma-write",[](Fixture& f){auto& m=f.find(ModuleKind::Dma,1);m.writeRegisterAt(m.memStart()+0x10,0,0);}},
        {"dma-wakeup",[](Fixture& f){f.find(ModuleKind::Dma,1).onWakeup(1000);}},
        {"clock-origin",[](Fixture& f){f.clock->startClock(1000);}},
        {"clock-prepare",[](Fixture& f){(void)f.clock->prepareClock(1000);}},
        {"clock-finish",[](Fixture& f){f.clock->finishClock(f.preparedToken,true);},2},
        {"clock-stop",[](Fixture& f){f.clock->stopClock();}},
        {"capture",[](Fixture& f){(void)f.accepted->acceptInputs(1000);},1},
        {"irq-publication",[](Fixture& f){(void)f.irq->sampleCheckedIrqs(0);},3},
        {"guard-release",[](Fixture& f){f.access->releaseCheckedPeripheralAccess();}},
        {"module-recreate",[](Fixture& f){(void)f.adapter->createModules();}}
    };
    unsigned cases=0;
    for(const auto& action:actions){
        Fixture f(chip);const auto saved=f.state(0);f.sync(0);
        if(action.dirty==1 || action.dirty==3)f.find(ModuleKind::Gpio,0).setInputLevel(0,true);
        if(action.dirty==2){auto& rcc=f.find(ModuleKind::Reset,0);rcc.writeRegisterAt(rcc.memStart()+0x40,0,0);const auto plan=f.clock->prepareClock(0);CHECK(plan);f.preparedToken=plan->token;}
        const auto baseline=action.dirty?f.state(0):saved;if(action.dirty==1)(void)f.irq->sampleCheckedIrqs(0);
        if(!action.dirty){const auto before=f.mutations;for(unsigned i=0;i<16;++i)CHECK(f.access->checkedPeripheralDeadline(0)==10000);CHECK(f.mutations==before);}
        CHECK(f.cpu.publish(0,1000000) && f.memory.publish(0,1000000) && f.settle.publish(0,1000000));
        unsigned denied=0,restored=0;
        auto event=Scheduler::makeSettledTimer([&]{
            auto token=f.scheduler.guardSpeculation([&]{++restored;});auto poll=f.scheduler.speculationPoll(token);f.scheduler.reserveSpeculationAccess(token);
            const auto window=f.scheduler.speculationInputWindow(token,1000000);
            CHECK(window.inputs.closed==!action.dirty);if(!action.dirty)CHECK(window.inputs.deadlineNs==10000);
            CHECK(((window.inputs.coveredKinds&InputDomain::bit(InputDomain::Kind::AcceptedInputs))!=0)==!action.dirty);
            // GPIO observations and a same-level input are pure accepted
            // observations. They must not acquire future CPU state or revoke.
            if(!action.dirty){auto& gpio=f.find(ModuleKind::Gpio,0);(void)gpio.isOutputEnabled(0);(void)gpio.outputLevel(0);(void)gpio.pullState(0);gpio.setInputLevel(0,false);CHECK(!poll.cancelled());}
            try{action.call(f);}catch(const std::logic_error&){++denied;}
            CHECK(denied==1 && poll.cancelled());
        });f.scheduler.setTimer(event,0,LockstepSync::Soft,1);f.scheduler.runUntil(0);
        CHECK(restored==1 && f.state(0)==baseline);std::cout<<"peripheralCase="<<action.name<<",denied=1,stateEqual=1\n";++cases;
    }
    std::cout<<"Peripheral raw passed: cases="<<cases<<" deadlineNs=10000 futureTimeAccepted=0\n";
}

static void native(const std::vector<uint8_t>& chip,const wchar_t* library){
    Fixture f(chip);auto flash=std::make_shared<std::vector<uint8_t>>(4096),ram=std::make_shared<std::vector<uint8_t>>(128*1024);
    put(*flash,0,0x2001f000);put(*flash,4,0x101);const uint8_t loop[]={0,0x20,4,0x49,0x0b,0x6c,1,0x30,0xc0,0x18,8,0x60,0xfa,0xe7};
    std::memcpy(flash->data()+0x100,loop,sizeof(loop));put(*flash,0x114,0x20000000);
    CheckedCpuSession cpu(library,"cortex-m4f",chip,{[](uint32_t,unsigned,uint64_t,LqMmioResult&)->uint32_t{CHECK(false);return 0;},[](uint32_t,uint32_t,unsigned,uint64_t,LqMmioResult&){CHECK(false);}});
    CHECK(!cpu.setAcceptedAccessGuard(f.scheduler.acceptedAccessView(),[&]{return f.cpu.invalidate();}));
    const int startStatus=cpu.start();if(startStatus)throw std::runtime_error("native session start status="+std::to_string(startStatus));
    const int flashStatus=cpu.map(0,flash,5),ramStatus=cpu.map(0x20000000,ram,3),resetStatus=cpu.reset(LQ_RESET_POWER);
    if(flashStatus || ramStatus || resetStatus)throw std::runtime_error("native setup refused flash="+std::to_string(flashStatus)+
        " ram="+std::to_string(ramStatus)+" reset="+std::to_string(resetStatus));
    auto run=[&](uint64_t left,const AcceptedAccessPermit* permit=nullptr){unsigned stalls=0;while(left){LqCpuCheckedRun r{};CHECK(!cpu.run(left,r,permit) && !r.time_status && r.result.cycles<=left);left-=r.result.cycles;if(!r.result.cycles)CHECK(++stalls<64);}};
    auto registers=[&](const AcceptedAccessPermit* permit=nullptr){std::array<uint64_t,17> result{};for(unsigned i=0;i<17;++i){unsigned bits=0;CHECK(!cpu.getReg(i==16?25:i,result[i],bits,permit) && bits==32);}return result;};
    run(2);const auto saved=*ram;const auto regs=registers();const auto model=f.state(1000);f.sync(1000);
    LqCpuCheckpointState origin{},opened{};CHECK(!cpu.checkpoint(origin));AcceptedAccessPermit permit;unsigned restored=0;
    auto event=Scheduler::makeSettledTimer([&]{
        CHECK(f.cpu.publish(1000,10000) && f.memory.publish(1000,10000) && f.settle.publish(1000,10000));
        auto token=f.scheduler.guardSpeculation([&]{LqCpuCheckpointState state{};LqCpuCheckpointResolution abort{sizeof(abort),0,opened.generation,opened.token,0};CHECK(!cpu.resolveCheckpoint(abort,state,&permit));++restored;});
        auto poll=f.scheduler.speculationPoll(token);f.scheduler.reserveSpeculationAccess(token);permit=f.scheduler.speculationAccessPermit(token);
        CHECK(f.scheduler.speculationInputWindow(token,20000).inputs.deadlineNs==10000);
        LqCpuCheckpointConfig config{sizeof(config),LQ_CPU_CHECKPOINT_EXPERIMENTAL,origin.generation,ram->size(),0,0};CHECK(!cpu.beginCheckpointPrefix(config,opened,&permit));run(16,&permit);CHECK(*ram!=saved);
        bool denied=false;try{(void)f.rd(ModuleKind::Timer,2,0x24,2000);}catch(const std::logic_error&){denied=true;}CHECK(denied && poll.cancelled() && f.scheduler.nowNs()==1000);
    });f.scheduler.setTimer(event,1000,LockstepSync::Soft,1);f.scheduler.runUntil(1000);
    CHECK(restored==1 && *ram==saved && registers()==regs && f.state(1000)==model);
    LqCpuCheckpointState final{};CHECK(!cpu.checkpoint(final) && !final.token && final.current_cycles==origin.current_cycles);
    CHECK(final.own.now_ps==origin.own.now_ps && final.own.phase==origin.own.phase && final.own.denominator==origin.own.denominator && final.own.period_num==origin.own.period_num && final.own.frequency_hz==origin.own.frequency_hz);
    for(unsigned attempt=0;;++attempt){const int status=cpu.close();if(!status)break;CHECK(attempt<1000 && (status==-EAGAIN || status==-EBUSY));std::this_thread::sleep_for(std::chrono::milliseconds(1));}
    std::cout<<"Peripheral native passed: RAM=128KiB registers=17 exactClock=1 modelEqual=1 restores=1 futureTimeAccepted=0\n";
}

// Observe real runtime modules while forwarding their actual implementations.
// Clock/memory capability certification is deliberately absent: the global
// window must remain refused even when AcceptedInputs has a proven interval.
class ObservedAdapter final:public IMcuAdapter,public CheckedAcceptedInputs,public CheckedPeripheralAccess,public CheckedIrqSource,public CheckedMemorySource {
    std::unique_ptr<IMcuAdapter> inner;
public:
    mutable std::vector<QemuModule*> modules;
    explicit ObservedAdapter(const std::vector<uint8_t>& chip):inner(makeCheckedStm32DmaAdapter(chip)){}
    const char* chipId()const override{return inner->chipId();}
    QemuLaunchSpec buildLaunchArgs(std::string_view path)const override{return inner->buildLaunchArgs(path);}
    std::span<const MemoryRegion> memoryRegions()const override{return inner->memoryRegions();}
    std::span<const PinMapping> pinMap()const override{return inner->pinMap();}
    std::vector<std::unique_ptr<QemuModule>> createModules()const override{auto values=inner->createModules();modules.clear();for(auto& p:values)modules.push_back(p.get());return values;}
    bool usesAcceptedInputs()const override{return dynamic_cast<CheckedAcceptedInputs&>(*inner).usesAcceptedInputs();}
    bool acceptInputs(uint64_t at)override{return dynamic_cast<CheckedAcceptedInputs&>(*inner).acceptInputs(at);}
    std::optional<uint64_t> acceptedInputsStableUntil(uint64_t at)const override{return dynamic_cast<const CheckedAcceptedInputs&>(*inner).acceptedInputsStableUntil(at);}
    bool bindCheckedPeripheralAccess(AcceptedAccessView view,Invalidate f)override{return dynamic_cast<CheckedPeripheralAccess&>(*inner).bindCheckedPeripheralAccess(std::move(view),std::move(f));}
    void releaseCheckedPeripheralAccess()override{dynamic_cast<CheckedPeripheralAccess&>(*inner).releaseCheckedPeripheralAccess();}
    std::optional<uint64_t> checkedPeripheralDeadline(uint64_t at)const override{return dynamic_cast<const CheckedPeripheralAccess&>(*inner).checkedPeripheralDeadline(at);}
    bool setCheckedMemoryAccessGuard(AccessGuard guard) override{return dynamic_cast<CheckedMemorySource&>(*inner).setCheckedMemoryAccessGuard(std::move(guard));}
    bool checkedMemoryInputReady() const override{return dynamic_cast<const CheckedMemorySource&>(*inner).checkedMemoryInputReady();}
    void bindCheckedMemory(std::span<const CheckedMemoryRegion> regions) override{dynamic_cast<CheckedMemorySource&>(*inner).bindCheckedMemory(regions);}
    std::vector<CheckedMemoryRange> takeCheckedMemoryWrites() override{return dynamic_cast<CheckedMemorySource&>(*inner).takeCheckedMemoryWrites();}
    void releaseCheckedMemory() noexcept override{dynamic_cast<CheckedMemorySource&>(*inner).releaseCheckedMemory();}
    std::vector<CheckedIrq> sampleCheckedIrqs(uint64_t at)override{return dynamic_cast<CheckedIrqSource&>(*inner).sampleCheckedIrqs(at);}
};
static void runtime(const std::vector<uint8_t>& chip,const wchar_t* library,bool dirtyOnly=false,unsigned memoryMode=0,
                    const wchar_t* firmware=nullptr,const wchar_t* descriptorPath=nullptr){
    plugins::GlobalPluginCache cache;session::SimulationSession session(cache);ObservedAdapter* adapter=nullptr;mcu::McuComponent* component=nullptr;
    session.components().registerFactory("peripheral-test",[&](const registry::ComponentParams&){auto a=std::make_unique<ObservedAdapter>(chip);adapter=a.get();auto c=std::make_unique<mcu::McuComponent>(std::move(a),session.scheduler());component=c.get();return c;});
    const auto index=session.addComponent("peripheral-test",{});session.scheduler().start();session.scheduler().pause();
    auto flash=std::make_shared<std::vector<uint8_t>>(4096),ram=std::make_shared<std::vector<uint8_t>>(128*1024);
    put(*flash,0,0x2001f000);put(*flash,4,0x101);(*flash)[0x100]=0x30;(*flash)[0x101]=0xbf;(*flash)[0x102]=0xfe;(*flash)[0x103]=0xe7;
    if(memoryMode){put(*flash,0x100,0x4902205a);put(*flash,0x104,0xbf306008);put(*flash,0x108,0xbf00e7fe);put(*flash,0x10c,0x20000040);}
    mcu::CheckedFirmware image;image.library=library;image.model="cortex-m4f";image.descriptor=chip;image.memory={{0,flash,5},{0x20000000,ram,3}};
    std::shared_ptr<mcu::CheckedMemoryStorage> ownedFlash,ownedRam;
    if(memoryMode==1 || memoryMode==2){
        ownedFlash=mcu::CheckedMemoryStorage::copy(0,*flash,5);
        image.memory[0]={};image.memory[0].base=0;image.memory[0].access=5;image.memory[0].size=4096;image.memory[0].managed=ownedFlash;
        std::fill(flash->begin(),flash->end(),0xcc);
        if(memoryMode==1){ownedRam=mcu::CheckedMemoryStorage::copy(0x20000000,*ram,3);
            image.memory[1]={};image.memory[1].base=0x20000000;image.memory[1].access=3;image.memory[1].size=128*1024;image.memory[1].managed=ownedRam;
            std::fill(ram->begin(),ram->end(),0xa5);}
    }
    if(memoryMode==3){mcu::CheckedFirmwareFile file;file.library=library;file.descriptor=descriptorPath;file.firmware=firmware;
        file.format=mcu::CheckedFirmwareFile::Format::Raw;file.managedMemory=false;session.loadCheckedMcuFirmwareFile(index,file);
    }else session.loadCheckedMcuFirmware(index,std::move(image));
    const bool complete=memoryMode==1 || memoryMode==3;
    const unsigned count=dirtyOnly?1:2;
    for(unsigned pass=0;pass<count;++pass){const unsigned dirty=dirtyOnly?1:pass;const uint64_t at=1000*(pass+1);
        unsigned denied=0,restored=0;std::exception_ptr failure;std::promise<void> done;auto future=done.get_future();
        auto probe=Scheduler::makeSettledTimer([&]{try{
            CHECK(session.scheduler().nowNs()==at && component->firmwareRunning());
            if(ownedFlash){CHECK(ownedFlash->read(0,0,4)==std::vector<uint8_t>({0,0xf0,1,0x20}));unsigned foreignDenied=0;
                std::thread foreign([&]{try{(void)ownedFlash->read(0,0,4);}catch(const std::logic_error&){++foreignDenied;}});foreign.join();CHECK(foreignDenied==1);}
            if(dirty)for(auto* module:adapter->modules)if(module->kind()==ModuleKind::Gpio && module->index()==0){module->setInputLevel(0,true);break;}
            auto token=session.scheduler().guardSpeculation([&]{++restored;});auto poll=session.scheduler().speculationPoll(token);session.scheduler().reserveSpeculationAccess(token);
            const auto window=session.scheduler().speculationInputWindow(token,at+1000000);
            if(!dirty && pass==0)std::cout<<"windowAudit=required:"<<window.inputs.requiredKinds<<",covered:"<<window.inputs.coveredKinds
                <<",missing:"<<window.inputs.missingKinds<<",producers:"<<window.inputs.producers<<",unknown:"<<window.inputs.unknown<<"\n";
            CHECK(!window.inputs.closed && ((window.inputs.coveredKinds&InputDomain::bit(InputDomain::Kind::AcceptedInputs))!=0)==!dirty);
            CHECK(((window.inputs.coveredKinds&InputDomain::bit(InputDomain::Kind::BorrowedMemory))!=0)==
                  (!memoryMode || complete || (memoryMode==2 && !dirty)));
            CHECK(window.inputs.coveredKinds&InputDomain::bit(InputDomain::Kind::NativeCpu));
            if(complete || !memoryMode)CHECK(window.inputs.unknown==2*dirty);
            else CHECK(window.inputs.unknown==1+2*dirty);
            if(!memoryMode)std::cout<<"memoryControllerCovered="<<!dirty<<",acceptedInputsCovered="<<!dirty<<",nativeCpuCovered=1,globalWindowClosed=0\n";
            else std::cout<<"ownedMemoryMode="<<memoryMode<<",dirty="<<dirty<<",unknown="<<window.inputs.unknown<<",ownershipCovered="<<complete<<"\n";
            if(ownedFlash){unsigned privateDenied=0;try{(void)ownedFlash->read(0,0,4);}catch(const std::logic_error&){++privateDenied;}
                CHECK(privateDenied==1 && poll.cancelled());}
            try{component->acceptCheckedInputs(at);}catch(const std::logic_error&){++denied;}
            CHECK(poll.cancelled());
        }catch(...){failure=std::current_exception();}});
        auto tail=Scheduler::makeSettledTimer([&]{try{if(ownedRam)CHECK(ownedRam->read(0,64,4)==std::vector<uint8_t>({0x5a,0,0,0}));}
            catch(...){failure=std::current_exception();}session.scheduler().pause();done.set_value();});
        session.scheduler().setTimer(probe,at,LockstepSync::Quiet,1);session.scheduler().setTimer(tail,at+1,LockstepSync::Quiet,1);session.scheduler().resume();
        CHECK(future.wait_for(std::chrono::seconds(15))==std::future_status::ready);
        const auto logs=component->qemuLogs();const bool alive=component->firmwareRunning();
        if(failure){session.stopSimulation();std::rethrow_exception(failure);}
        const bool fault=logs.find("checked accepted inputs failed")!=std::string::npos;
        std::cout<<"peripheralRuntimeObserved="<<dirty<<",denied="<<denied<<",faultLogged="<<fault<<"\n";
        CHECK(alive && restored==1 && denied==1 && !fault);
        std::cout<<"peripheralRuntime="<<dirty<<",denied=1,noFaultLatched=1,restores=1,globalWindowClosed=0\n";
    }
    session.stopSimulation();
    if(ownedFlash){CHECK(ownedFlash->read(0,0,4)==std::vector<uint8_t>({0,0xf0,1,0x20}));
        CHECK((*flash)[0]==0xcc);std::cout<<"ownedObservations=privateDenied,foreignDenied,acceptedCopy,retiredCopy,inputIndependent\n";}
    if(ownedRam){CHECK(ownedRam->read(0,64,4)==std::vector<uint8_t>({0x5a,0,0,0}));CHECK((*ram)[64]==0xa5);}
    std::cout<<"Peripheral runtime passed: epochs=1 probes="<<count<<" automaticPublication="<<!dirtyOnly<<" dirtyRefused=1 futureTimeAccepted=0\n";
}
static void loader(const wchar_t* chip,const wchar_t* library,const wchar_t* firmware){
    mcu::CheckedFirmwareFile file;file.library=library;file.descriptor=chip;file.firmware=firmware;file.format=mcu::CheckedFirmwareFile::Format::Raw;
    auto legacy=mcu::loadCheckedFirmwareFile(file);file.managedMemory=true;auto owned=mcu::loadCheckedFirmwareFile(file);
    CHECK(legacy.memory.size()==owned.memory.size());std::shared_ptr<mcu::CheckedMemoryStorage> common;
    std::vector<uint8_t> boot,flash;
    for(size_t i=0;i<owned.memory.size();++i){const auto& before=legacy.memory[i];const auto& map=owned.memory[i];
        CHECK(before.host && before.owner && !before.managed);CHECK(map.managed && !map.host && !map.owner && !map.bytes);
        if(common)CHECK(common==map.managed);else common=map.managed;
        const auto bytes=map.managed->read(map.managedRegion,0,map.size);
        CHECK(bytes==std::vector<uint8_t>(static_cast<uint8_t*>(before.host),static_cast<uint8_t*>(before.host)+before.size));
        if(map.base==0)boot=map.managed->read(map.managedRegion,0,256);
        if(map.base==0x08000000)flash=map.managed->read(map.managedRegion,0,256);
    }
    CHECK(!boot.empty() && boot==flash);
    std::cout<<"Owned loader passed: maps="<<owned.memory.size()<<" aliasesEqual=1 legacyEqual=1 rawViewsExposed=0 nativeCalls=0\n";
}
int wmain(int argc,wchar_t** argv){try{
    CHECK(argc==4 || argc==5);const auto chip=descriptor(argv[1]);const std::wstring mode=argv[3];
    if(mode==L"raw")raw(chip);else if(mode==L"native")native(chip,argv[2]);
    else if(mode==L"runtime-owned" || mode==L"runtime-mixed")runtime(chip,argv[2],false,mode==L"runtime-owned"?1:2);
    else if(mode==L"runtime-file"){CHECK(argc==5);runtime(chip,argv[2],false,3,argv[4],argv[1]);}
    else if(mode==L"loader"){CHECK(argc==5);loader(argv[1],argv[2],argv[4]);}
    else{CHECK(mode==L"runtime" || mode==L"runtime-dirty");runtime(chip,argv[2],mode==L"runtime-dirty");}
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
