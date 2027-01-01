/* Real Scheduler/RC rollback + AVR completion-time IO/IRQ/cancellation.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "mcu/lqemu/CheckedCpuScheduler.hpp"
#include "simulation/ComponentMatrixView.hpp"
#include "components/passive/Capacitor.hpp"
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <future>
#include <iostream>
#include <thread>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
using namespace lasecsimul;
using namespace lasecsimul::simulation;
using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
int main(int argc,char **argv)
{
    try{
        CHECK(argc==6);const std::string model=argv[3],mode=argv[4],rate=argv[5];
        CHECK(mode=="rc" || mode=="odd" || mode=="irq" || mode=="cancel" || mode=="missing");
        const uint64_t readNs=mode=="odd"?188:125,writeNs=mode=="odd"?313:250;
        std::ifstream file(argv[2],std::ios::binary);std::vector<uint8_t> descriptor((std::istreambuf_iterator<char>(file)),{});CHECK(!descriptor.empty());
        if(mode=="missing"){
            Scheduler* active=nullptr;Scheduler scheduler(0,[&]{active->dirtySet().clear();return false;});active=&scheduler;
            bool prepared=false,called=false;int observed=0;std::promise<void> done;auto future=done.get_future();
            CheckedCpuScheduler::Board board;board.acceptedInterrupt=[&](uint32_t,uint64_t){called=true;};
            board.read=[&](uint32_t,unsigned,uint64_t){called=true;return CheckedCpuScheduler::Read{};};
            board.write=[&](uint32_t,uint32_t,unsigned,uint64_t){called=true;};
            CheckedCpuScheduler driver(scheduler,argv[1],model,descriptor,std::move(board),[](const auto&){});
            scheduler.scheduleAt(0,[&]{observed=driver.start([&](auto&){prepared=true;return 0;});const int closed=driver.close();if(closed)observed=closed;scheduler.pause();done.set_value();});
            scheduler.start();CHECK(future.wait_for(std::chrono::seconds(10))==std::future_status::ready);scheduler.stop();
            CHECK(observed==-ENOTSUP && !prepared && !called && scheduler.nowNs()==0);
            std::cout<<"Core AVR interrupt receipts: missing capability refused before prepare/cycles, handle retired\n";return 0;
        }
        const uint32_t ramSize=model=="atmega32u4"?2560:2048;
        auto flash=std::make_shared<std::vector<uint8_t>>(32768,0xff),ram=std::make_shared<std::vector<uint8_t>>(ramSize,0xa5);
        std::weak_ptr<std::vector<uint8_t>> flashLease=flash,ramLease=ram;
        auto word=[&](unsigned at,unsigned value){(*flash)[2*at]=uint8_t(value);(*flash)[2*at+1]=uint8_t(value>>8);};
        word(0,0x9100);word(1,0x23);word(2,0x9300);word(3,0x25);word(4,0x9518); // LDS/STS r16; RETI vector
        if(mode=="odd"){word(0,0);word(1,0x9100);word(2,0x23);word(3,0x9300);word(4,0x25);}
        CircuitGroup group({0});const std::unordered_map<std::string,uint32_t> pins{{"p",0},{"n",kReferenceLocalIndex}};
        components::Capacitor capacitor({Pin{"p"},Pin{"n"}},1e-10);
        bool integrating=false;uint64_t published=0,accepted=0,rejected=0;double sensor=0,reference=0;
        unsigned reads=0,writes=0,irqReceipts=0;uint32_t sample=0,receipt=0;bool raised=false,lowered=false,reentryBlocked=false;
        Scheduler *self=nullptr;CheckedCpuScheduler *owner=nullptr;
        Scheduler scheduler(4,[&]{
            if(integrating){ComponentMatrixView source(group,pins,1);source.addConductanceToGround(Pin{"p"},.001);source.addCurrentToGround(Pin{"p"},.001);source.commit();
                ComponentMatrixView cap(group,pins,2);capacitor.stamp(cap);cap.commit();group.factor();group.solve();CHECK(!group.singular());
                ComponentMatrixView candidate(group,pins,2);capacitor.stamp(candidate);candidate.commit();}
            self->dirtySet().clear();return false;
        });self=&scheduler;
        scheduler.setRealTimeRate(rate=="switch"?1:std::stod(rate));scheduler.setMaximumTimeStepNs(47);scheduler.configureAdaptiveTimeStep(2,1,true);
        scheduler.setTimeStepCallbacks([&](uint64_t from,uint64_t to){integrating=true;capacitor.beginTransientStep({to,to-from,IntegrationMethod::BackwardEuler,accepted});scheduler.dirtySet().insert(0);},
            [&](uint64_t from,uint64_t to,bool boundary){
                if(!boundary && !rejected && to-from>1){++rejected;capacitor.rollbackTransientStep();integrating=false;return Scheduler::TimeStepDecision{false,4,true};}
                capacitor.commitTransientStep();integrating=false;++accepted;const double dt=double(to-from);reference=(100*reference+dt)/(100+dt);
                CHECK(std::abs(group.valueOf(0)-reference)<1e-8);return Scheduler::TimeStepDecision{true,0,true};});
        scheduler.setStableStepCallback([&](uint64_t at){published=at;sensor=group.valueOf(0);});
        std::promise<void> done;auto future=done.get_future();std::exception_ptr failure;
        auto fail=[&]{failure=std::current_exception();scheduler.pause();done.set_value();};
        CheckedCpuScheduler driver(scheduler,argv[1],model,descriptor,{
            [&](uint32_t address,unsigned size,uint64_t at){
                CHECK(mode!="cancel" && address==0x800023 && size==1 && at==readNs && scheduler.nowNs()==readNs && published==readNs && rejected==1);
                LqCpuCheckpointConfig checkpointConfig{sizeof(LqCpuCheckpointConfig),LQ_CPU_CHECKPOINT_EXPERIMENTAL,1,4096,0,0};
                LqCpuCheckpointState checkpointState{};
                CHECK(owner && owner->session().beginCheckpoint(checkpointConfig,checkpointState)==-EBUSY);
                CHECK(owner->session().setIrq(0,true)==-EBUSY && owner->session().close()==-EBUSY);
                reentryBlocked=true;
                CHECK(std::abs(sensor-reference)<1e-8 && sensor>0);sample=uint32_t(sensor*255);CHECK(sample>0 && sample<255);++reads;
                return CheckedCpuScheduler::Read{sample,[&,at]{CHECK(scheduler.nowNs()==at && !receipt);receipt=sample;}};
            },[&](uint32_t address,uint32_t value,unsigned size,uint64_t at){
                CHECK((mode=="rc" || mode=="odd") && address==0x800025 && size==1 && at==writeNs && scheduler.nowNs()==writeNs && receipt==sample && value==sample);
                ++writes;CHECK(owner->requestStop());
            },{},{},{},[&](uint32_t line,uint64_t at){
                CHECK(mode=="irq" && line==1 && at==375 && scheduler.nowNs()==at && published==at && raised && lowered && !irqReceipts);
                CHECK(!owner->session().setIrq(line,false)); // outside native callback/locks
                ++irqReceipts;
            }},[&](const CheckedCpuScheduler::Result& result){
                try{
                    CHECK(!result.status && !result.exception && result.cancelled && rejected==1);
                    CHECK(irqReceipts==(mode=="irq"?1u:0u));
                    if(mode=="cancel")CHECK(!reads && !writes && !result.cycles && !result.instructions && scheduler.nowNs()==60);
                    else if(mode=="rc" || mode=="odd")CHECK(reads==1 && writes==1 && reentryBlocked && result.cycles==(mode=="odd"?5u:4u) && result.instructions==(mode=="odd"?3u:2u) && scheduler.nowNs()==writeNs);
                    else {CHECK(reads==1 && reentryBlocked && !writes && raised && lowered && result.cycles==6 && result.instructions==1 && scheduler.nowNs()==375);
                        uint64_t sp=0,pc=0;unsigned bits=0;CHECK(!owner->session().getReg(33,sp,bits) && sp==0x100+ramSize-3);
                        CHECK(!owner->session().getReg(34,pc,bits) && pc==8);}
                    CHECK(!owner->close() && flashLease.expired() && ramLease.expired());
#ifdef _WIN32
                    CHECK(!GetModuleHandleA(argv[1]));
#endif
                }catch(...){failure=std::current_exception();}
                scheduler.pause();done.set_value();
            },4096,CheckedCpuScheduler::Inputs::Continuous,
            [&](uint64_t at){if(mode=="irq" && at==375)CHECK(owner->requestStop());});owner=&driver;
        scheduler.scheduleAt(0,[&]{try{
            CHECK(!driver.start([&](CheckedCpuSession& cpu){
                CHECK(!cpu.map(0,flash,5) && !cpu.map(0x800100,ram,3) && !cpu.mapMmio(0x800023,3,3));
                flash.reset();ram.reset();CHECK(!cpu.reset(LQ_RESET_POWER));CHECK(cpu.supportsStepPlanning());
                return mode=="irq"?cpu.setReg(32,0x80):0;
            }));
        }catch(...){fail();}});
        if(mode=="cancel")scheduler.scheduleAt(60,[&]{try{CHECK(owner->requestStop());}catch(...){fail();}});
        if(mode=="irq"){
            scheduler.scheduleAt(60,[&]{try{CHECK(!owner->session().setIrq(1,true));raised=true;owner->wakeForInput();}catch(...){fail();}});
            scheduler.scheduleAt(200,[&]{try{CHECK(!owner->session().setIrq(1,false));lowered=true;
                uint64_t sp=0;unsigned bits=0;CHECK(!owner->session().getReg(33,sp,bits) && sp==0x100+ramSize-1);owner->wakeForInput();}catch(...){fail();}});
        }
        if(rate=="switch"){
            scheduler.scheduleAt(100,[&]{scheduler.setRealTimeRate(3);});scheduler.scheduleAt(180,[&]{scheduler.setRealTimeRate(0);});
        }
        scheduler.start();if(future.wait_for(std::chrono::seconds(15))!=std::future_status::ready){std::cerr<<"AVR Scheduler timeout\n";std::_Exit(2);}
        scheduler.stop();if(failure)std::rethrow_exception(failure);
        std::cout<<"Core AVR planned Scheduler: model="<<model<<" mode="<<mode<<" rate="<<rate<<" readNs="<<(reads?readNs:0)
                 <<" writeNs="<<(writes?writeNs:0)<<" irqNs="<<(mode=="irq"?375:0)<<" reads="<<reads<<" writes="<<writes
                 <<" reentryBlocked="<<reentryBlocked<<" rollback="<<rejected<<" leases=retired dll=unloaded\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
