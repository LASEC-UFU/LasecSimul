// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcu/lqemu/CheckedCpuScheduler.hpp"
#include "simulation/ComponentMatrixView.hpp"
#include "components/passive/Capacitor.hpp"
#include "lqemu/chip_cpu.h"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <future>
#include <iostream>
#include <iterator>
#include <thread>
using namespace lasecsimul;
using namespace lasecsimul::simulation;
using namespace lasecsimul::mcu::lqemu;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
static void put32(std::vector<uint8_t>& b,size_t p,uint32_t n)
{for(unsigned i=0;i<4;++i)b.at(p+i)=static_cast<uint8_t>(n>>(8*i));}
int wmain(int argc,wchar_t** argv)
{
    try{
        CHECK(argc==4 || argc==5);const bool lookahead=argc==5 && std::wcscmp(argv[4],L"lookahead")==0;
        const bool batch=argc==5 && std::wcscmp(argv[4],L"batch")==0;
        const bool fast=argc==5 && std::wcscmp(argv[4],L"fast")==0;
        std::ifstream file(std::filesystem::path(argv[2]),std::ios::binary);CHECK(file.good());
        std::vector<uint8_t> descriptor{std::istreambuf_iterator<char>(file),{}};
        LqChipCpuConfig config{};CHECK(lq_chip_cpu_config(descriptor.data(),descriptor.size(),&config));
        if(fast || batch){LqChipView view{};CHECK(lq_chip_open(&view,descriptor.data(),descriptor.size()));
            const auto* cpu=lq_chip_record(&view,LQ_CHIP_CPU,0);CHECK(cpu);
            put32(descriptor,static_cast<size_t>(cpu-descriptor.data())+8,168'000'000);config.reset_hz=168'000'000;}
        auto edge=[&](uint64_t n){return (n*1000000000+config.reset_hz-1)/config.reset_hz;};
        CircuitGroup group({0});
        const std::unordered_map<std::string,uint32_t> pins{{"p",0},{"n",kReferenceLocalIndex}};
        components::Capacitor capacitor({Pin{"p"},Pin{"n"}},1e-10);
        bool integrating=false;uint64_t published=0,accepted=0,rejected=0,windowedBatches=0,windowAttempts=0,windowRefusals=0;
        uint32_t windowRequiredKinds=0,windowMissingKinds=0;bool ioAdmissionAvailable=false;
        double sensor=0,reference=0;uint32_t sample=0,receipt=0;
        std::vector<uint64_t> acceptedTimes;
        Scheduler* self=nullptr;
        Scheduler scheduler(4,[&]{
            if(integrating){
                // One-node Norton equivalent of a 1 V source and 1 kohm
                // resistor, with the production capacitor companion model.
                ComponentMatrixView source(group,pins,1);source.addConductanceToGround(Pin{"p"},.001);
                source.addCurrentToGround(Pin{"p"},.001);source.commit();
                ComponentMatrixView cap(group,pins,2);capacitor.stamp(cap);cap.commit();
                group.factor();group.solve();CHECK(!group.singular());
                // Capture the solved candidate voltage just as the repeated
                // settle pass does; the history still belongs to last commit.
                ComponentMatrixView candidate(group,pins,2);capacitor.stamp(candidate);candidate.commit();
            }
            self->dirtySet().clear();return false;
        });self=&scheduler;
        auto memoryInput=scheduler.registerInputProducer(InputDomain::Kind::BorrowedMemory);
        scheduler.setRealTimeRate(std::stod(argv[3]));scheduler.setMaximumTimeStepNs(47);
        scheduler.configureAdaptiveTimeStep(2,1,true);
        scheduler.setTimeStepCallbacks([&](uint64_t from,uint64_t to){
            integrating=true;capacitor.beginTransientStep({to,to-from,IntegrationMethod::BackwardEuler,accepted});
            scheduler.dirtySet().insert(0);
        },[&](uint64_t from,uint64_t to,bool boundary){
            // Force one genuine rollback before the first CPU clock edge.
            if(!boundary && !rejected && to-from>1){++rejected;capacitor.rollbackTransientStep();integrating=false;
                return Scheduler::TimeStepDecision{false,4,true};}
            capacitor.commitTransientStep();integrating=false;++accepted;acceptedTimes.push_back(to);
            const double dt=static_cast<double>(to-from);reference=(100*reference+dt)/(100+dt);
            CHECK(std::abs(group.valueOf(0)-reference)<1e-8);
            return Scheduler::TimeStepDecision{true,0,true};
        });
        scheduler.setStableStepCallback([&](uint64_t at){published=at;sensor=group.valueOf(0);});
        std::promise<void> done;auto future=done.get_future();std::exception_ptr failure;
        auto flash=std::make_shared<std::vector<uint8_t>>(4096),ram=std::make_shared<std::vector<uint8_t>>(128*1024);
        std::weak_ptr<std::vector<uint8_t>> flashLease=flash,ramLease=ram;
        put32(*flash,0,0x2001f000);put32(*flash,4,0x101);
        const uint8_t code[]={3,0x49,8,0x68,0x48,0x60,0x30,0xbf};
        std::copy(std::begin(code),std::end(code),flash->begin()+0x100);put32(*flash,0x110,0x40000000);
        CheckedCpuScheduler* owner=nullptr;
        CheckedCpuScheduler::Board board{
            [&](uint32_t address,unsigned size,uint64_t at){
                CHECK(address==0x40000000 && size==4 && at==edge(2));
                if(lookahead){CHECK(scheduler.nowNs()<at);sample=1234;}
                else {CHECK(scheduler.nowNs()==at && published==at && rejected==1);
                    CHECK(std::abs(sensor-reference)<1e-8 && sensor>0);
                    sample=static_cast<uint32_t>(sensor*1000000);
                    CHECK(sample==static_cast<uint32_t>(reference*1000000));}
                return CheckedCpuScheduler::Read{sample,[&,at]{CHECK(scheduler.nowNs()==at && receipt==0);receipt=sample;}};
            },[&](uint32_t address,uint32_t value,unsigned size,uint64_t at){
                CHECK(address==0x40000004 && size==4 && at==edge(3) && scheduler.nowNs()==at);
                CHECK(value==sample && receipt==sample && sample>0);CHECK(owner->requestStop());
            },{},{},{},{},batch?std::function<void(uint64_t)>{[&](uint64_t at){CHECK(memoryInput.publish(at,at+1'000'000));}}:
                std::function<void(uint64_t)>{}};
        CheckedCpuScheduler driver(scheduler,argv[1],"cortex-m4f",descriptor,std::move(board),[&](const CheckedCpuScheduler::Result& result){
                try{windowedBatches=result.windowedBatches;windowAttempts=result.windowAttempts;windowRefusals=result.windowRefusals;
                    windowRequiredKinds=result.windowRequiredKinds;windowMissingKinds=result.windowMissingKinds;
                    ioAdmissionAvailable=result.ioAdmissionAvailable;
                    CHECK(result.status==0 && result.cancelled && result.cycles==3 && result.instructions==3 && rejected==1);
                    CHECK(!batch || !ioAdmissionAvailable ||
                          (windowedBatches>0 && windowRefusals==0 && windowMissingKinds==0));
                    CHECK(scheduler.nowNs()==edge(3) && sample>0 && receipt==sample);
                    uint64_t value=0;unsigned bits=0;CHECK(owner->session().getReg(0,value,bits)==0 && value==sample);
                }catch(...){failure=std::current_exception();}
                auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
                for(;;){int status=owner->close();if(!status)break;
                    if((status!=-EAGAIN && status!=-EBUSY) || std::chrono::steady_clock::now()>deadline){
                        if(!failure)failure=std::make_exception_ptr(std::runtime_error("continuous close failed"));break;}
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));}
                if(!flashLease.expired() || !ramLease.expired())failure=std::make_exception_ptr(std::runtime_error("continuous leases retained"));
                scheduler.pause();done.set_value();
            },4096,lookahead?CheckedCpuScheduler::Inputs::Discrete:CheckedCpuScheduler::Inputs::Continuous);owner=&driver;
        scheduler.scheduleAt(0,[&]{try{CHECK(driver.start([&](CheckedCpuSession& cpu){
            CHECK(cpu.map(0,flash,5)==0 && cpu.map(0x20000000,ram,7)==0 && cpu.mapMmio(0x40000000,8,3)==0);
            flash.reset();ram.reset();return cpu.reset(LQ_RESET_POWER);
        })==0);
        }catch(...){failure=std::current_exception();scheduler.pause();done.set_value();}});
        scheduler.start();if(future.wait_for(std::chrono::seconds(20))!=std::future_status::ready){std::cerr<<"continuous timeout\n";std::_Exit(2);}
        scheduler.stop();if(failure)std::rethrow_exception(failure);
        std::cout<<"Core "<<(lookahead?"discrete MMIO lookahead":batch?"continuous reserved batch":fast?"continuous fast single-step":"continuous RC")<<": hz="<<config.reset_hz<<" sample="<<sample<<" readNs="<<edge(2)<<" writeNs="<<edge(3)
                 <<" cycles=3 instructions=3 windowedBatches="<<windowedBatches<<" windowAttempts="<<windowAttempts
                 <<" windowRefusals="<<windowRefusals<<" requiredKinds="<<windowRequiredKinds<<" missingKinds="<<windowMissingKinds
                 <<" ioAdmission="<<ioAdmissionAvailable<<" rejected="<<rejected<<" closed=1 accepted=";
        for(auto at:acceptedTimes)std::cout<<at<<',';std::cout<<'\n';return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
