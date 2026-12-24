// SPDX-License-Identifier: GPL-3.0-or-later
#include "CheckedSam3xAdapter.hpp"
#include "CheckedAcceptedInputs.hpp"
#include "CheckedClockSource.hpp"
#include "CheckedFirmwareProfile.hpp"
#include "CheckedIrqSource.hpp"
#include "CheckedTimedModule.hpp"
#include "lqemu/chip_cpu.h"
#include "lqemu/sam_pio.h"
#include "lqemu/sam_pmc.h"
#include "lqemu/sam_uotghs.h"
#include "lqemu/sam_adc.h"
#include "lqemu/sam_uart.h"
#include "lasecsimul/mcu_abi.h"
#include "lasecsimul/MonitorByteQueue.hpp"
#include <array>
#include <algorithm>
#include <cmath>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
namespace lasecsimul::mcu::lqemu {
namespace {
constexpr std::array<uint32_t,4> masks{0x3fffffff,0xffffffff,0x7ffffffe,0x7ff};
constexpr double supply=3.3,driveOhms=46,pullOhms=100000;
constexpr std::array<unsigned,15> adcPort{0,0,0,0,0,0,0,0,1,1,1,1,1,1,1};
constexpr std::array<unsigned,15> adcBit{2,3,4,6,22,23,24,16,12,13,17,18,19,20,21};
struct Shape {const char* name;const char* ip;const char* version;uint32_t base,size;ModuleKind kind;unsigned index;};
constexpr std::array<Shape,11> shapes{{
    {"PMC","sam-pmc","bootstrap",0x400e0600,0x110,ModuleKind::Reset,0},
    {"EEFC0","sam-eefc","wait-state",0x400e0a00,0x10,ModuleKind::Flash,0},
    {"EEFC1","sam-eefc","wait-state",0x400e0c00,0x10,ModuleKind::Flash,1},
    {"PIOA","sam-pio","digital",0x400e0e00,0x100,ModuleKind::Gpio,0},
    {"PIOB","sam-pio","digital",0x400e1000,0x100,ModuleKind::Gpio,1},
    {"PIOC","sam-pio","digital",0x400e1200,0x100,ModuleKind::Gpio,2},
    {"PIOD","sam-pio","digital",0x400e1400,0x100,ModuleKind::Gpio,3},
    {"WDT","sam-wdt","disable-only",0x400e1a50,0xc,ModuleKind::Timer,0},
    {"UOTGHS","sam-uotghs","device-control",0x400ac000,0x1000,ModuleKind::Power,0},
    {"ADC","sam-adc","software-single-ended",0x400c0000,0x128,ModuleKind::Adc,0},
    {"UART","sam-uart","asynchronous",0x400e0800,0x128,ModuleKind::Usart,0}
}};
struct Signals {
    LqSamPmc clock{},candidate{};std::array<LqSamPio,4> pio{};
    LqSamUotghs usb{};LqSamAdc adc{},adcCandidate{};LqSamUart uart{},uartCandidate{};
    bool usbProfile=false,adcProfile=false,uartProfile=false;
    std::array<MonitorByteQueue,2> uartMonitor;
    std::array<uint32_t,4> pads{},pending{};
    std::array<std::array<double,32>,4> voltage{};
    std::array<std::array<double,32>,4> acceptedVoltage{};
    std::array<std::array<uint64_t,32>,4> stamps{};
    std::array<uint32_t,2> fmr{};
    bool active=false,planned=false,prepared=false,observed=false,wdWritten=false;
    uint64_t accepted=0,token=0,preparedAt=0;uint32_t wdmr=0x3fff2fff;
    std::function<void(const CheckedSam3xAccess&)> observer;
    explicit Signals(std::function<void(const CheckedSam3xAccess&)> f,bool enableUsb,bool enableAdc,bool enableUart):usbProfile(enableUsb),adcProfile(enableAdc),uartProfile(enableUart),observer(std::move(f)){
        for(unsigned p=0;p<4;++p)if(!lq_sam_pio_init(&pio[p],{masks[p],0,p==1?0x0fffffff:masks[p],0}))throw std::runtime_error("invalid SAM PIO configuration");
        if(uartProfile)lq_sam_pmc_init_uart(&clock,0);else if(adcProfile)lq_sam_pmc_init_adc(&clock,0);else if(usbProfile)lq_sam_pmc_init_usb(&clock,0);else lq_sam_pmc_init(&clock,0);
        lq_sam_uotghs_init(&usb);
        if(!lq_sam_adc_init(&adc,0,3300000) || !lq_sam_adc_clock(&adc,false,clock.hz,0))throw std::runtime_error("invalid SAM ADC configuration");
        if(!lq_sam_uart_init(&uart,0,clock.hz))throw std::runtime_error("invalid SAM UART configuration");
    }
    void note(uint64_t at,uint32_t addr,uint32_t value,bool write)const{if(observer)observer({at,clock.hz,addr,value,write});}
    void stage(uint64_t at){
        if(!active || at<accepted)throw std::runtime_error("SAM PMC requires an active monotonic epoch");
        candidate=planned?candidate:clock;
        if(!lq_sam_pmc_advance(&candidate,at))throw std::runtime_error("SAM PMC transition/time refused");
    }
    bool adcOwns(unsigned port,unsigned bit)const{
        if(adcProfile)for(unsigned ch=0;ch<15;++ch)if(adcPort[ch]==port && adcBit[ch]==bit && (adc.channels&(1u<<ch)))return true;
        return false;
    }
    bool uartMux(unsigned port,unsigned bit)const{
        return uartProfile && port==0 && (bit==8 || bit==9) && !(pio[0].psr&(1u<<bit)) && !(pio[0].absr&(1u<<bit));
    }
    void reserveUart(const LqSamUart& next){
        const auto sent=next.tx_sequence-uart.tx_sequence,received=next.rx_sequence-uart.rx_sequence;
        // No guest write can interleave with a single model operation: at
        // most the active frame and the previous holding byte can complete.
        if(sent>2 || received>1)throw std::logic_error("SAM UART monitor completion sequence mismatch");
        uartMonitor[1].reserve(size_t(sent));uartMonitor[0].reserve(size_t(received));
    }
    void commitUart(const LqSamUart& next){
        reserveUart(next); // storage failure precedes changes to registers/time.
        const auto sent=next.tx_sequence-uart.tx_sequence,received=next.rx_sequence-uart.rx_sequence;
        const auto shifted=uint8_t((uart.tx_bits>>1)&255),holding=uart.thr;
        uart=next;
        if(sent)uartMonitor[1].push(shifted);
        if(sent==2)uartMonitor[1].push(holding);
        if(received)uartMonitor[0].push(uart.rx_completed);
    }
    static void flashRate(uint64_t hz,const std::array<uint32_t,2>& modes){
        constexpr std::array<uint64_t,5> limits{22500000,34000000,53000000,78000000,84000000};
        for(auto mode:modes){const auto ws=(mode>>8)&15;if(hz>limits[std::min<unsigned>(ws,4)])throw std::runtime_error("SAM EEFC wait states insufficient for requested clock");}
    }
};
class Module final:public QemuModule,public CheckedTimedModule {
    std::shared_ptr<Signals> s;unsigned slot;
    std::runtime_error unsupported(const char* operation,uint64_t address,uint64_t at,uint32_t value=0)const{
        std::ostringstream message;message<<"unsupported SAM register "<<operation<<" peripheral="<<shapes[slot].name
            <<" address=0x"<<std::hex<<address<<" offset=0x"<<(address-memStart());
        if(std::string_view(operation)=="write")message<<" value=0x"<<value;
        message<<" at_ns="<<std::dec<<at;return std::runtime_error(message.str());
    }
    uint32_t offset(uint64_t address)const{
        if(!owns(address) || (address&3))throw std::runtime_error("SAM register requires an aligned word");
        return uint32_t(address-memStart());
    }
    bool valid(unsigned pin)const{return slot>=3 && slot<=6 && pin<32 && (masks[slot-3]&(1u<<pin));}
public:
    Module(std::shared_ptr<Signals> signals,unsigned n):QemuModule(shapes[n].kind,shapes[n].index,shapes[n].base,shapes[n].base+shapes[n].size-1),s(std::move(signals)),slot(n){}
    uint64_t readCheckedAt(uint64_t address,uint64_t at)override{
        const auto o=offset(address);uint32_t value=0;bool ok=false;
        if(!s->active || at<s->accepted)throw std::runtime_error("SAM read outside active monotonic epoch");
        if(slot==0){s->stage(at);ok=lq_sam_pmc_read(&s->candidate,o,4,&value);if(ok && lq_sam_pmc_deadline(&s->clock)<=at)s->planned=true;}
        else if(slot>=3 && slot<=6)ok=lq_sam_pio_read(&s->pio[slot-3],o,4,&value);
        else if(slot==1 || slot==2){if(o==0){value=s->fmr[slot-1];ok=true;}}
        else if(slot==7 && o==4){value=s->wdmr;ok=true;}
        else if(slot==8)ok=lq_sam_uotghs_read(&s->usb,o,4,&value);
        else if(slot==9)ok=lq_sam_adc_read(&s->adc,o,4,&value,at);
        else if(slot==10){auto next=s->uart;ok=lq_sam_uart_read(&next,o,4,&value,at);if(ok)s->commitUart(next);}
        if(!ok)throw unsupported("read",address,at);
        s->note(at,uint32_t(address),value,false);return value;
    }
    uint64_t readRegister(uint64_t address)override{
        // Core-only scheduling metadata outside the guest register window.
        // Guest MMIO still requires readCheckedAt() and its accepted timestamp.
        if(slot==10 && address==memStart()+LSDN_USART_CORE_RX_BUSY)return s->uart.rx_active;
        throw std::runtime_error("SAM read requires accepted Core time");
    }
    void writeRegister(uint64_t,uint64_t)override{throw std::runtime_error("SAM write requires accepted Core time");}
    void writeRegisterAt(uint64_t address,uint64_t value,uint64_t at)override{
        const auto o=offset(address);if(value>UINT32_MAX || !s->active || at<s->accepted)throw std::runtime_error("invalid SAM register write/time");
        bool ok=false;const auto v=uint32_t(value);
        if(slot==0){s->stage(at);ok=lq_sam_pmc_write(&s->candidate,o,4,v,at);if(ok)s->planned=true;}
        else if(slot>=3 && slot<=6){
            // The USB descriptor admits mux ownership of inactive peripherals:
            // PDR releases GPIO drive. Activating an absent producer still
            // fails through its unavailable clock/registers. Legacy stays strict.
            if(o==4 && (v&masks[slot-3]) && !s->usbProfile)
                throw std::runtime_error(std::string("SAM peripheral A/B routing is not implemented; ")+unsupported("write",address,at,v).what());
            ok=lq_sam_pio_write(&s->pio[slot-3],o,4,v);
        }else if(slot==1 || slot==2){
            if(o==0 && !(v&~0xf00)){auto modes=s->fmr;modes[slot-1]=v;Signals::flashRate(s->clock.hz,modes);s->fmr=modes;ok=true;}
        }else if(slot==7 && o==4){
            if(s->wdWritten)ok=true;
            else if(v==0x8000){s->wdmr=v;s->wdWritten=true;ok=true;}
        }else if(slot==8)ok=lq_sam_uotghs_write(&s->usb,o,4,v);
        else if(slot==9)ok=lq_sam_adc_write(&s->adc,o,4,v,at);
        else if(slot==10){auto next=s->uart;ok=lq_sam_uart_write(&next,o,4,v,at);if(ok)s->commitUart(next);}
        if(!ok)throw unsupported("write",address,at,v);s->note(at,uint32_t(address),v,true);
    }
    bool isOutputEnabled(uint32_t pin)const override{
        if(!valid(pin) || s->adcOwns(slot-3,pin))return false;
        if(s->uartMux(slot-3,pin))return pin==9;
        return lq_sam_pio_pad(&s->pio[slot-3],pin).enabled;
    }
    bool outputLevel(uint32_t pin)const override{
        if(!valid(pin))return false;
        return s->uartMux(slot-3,pin) && pin==9?lq_sam_uart_tx_level(&s->uart):lq_sam_pio_pad(&s->pio[slot-3],pin).high;
    }
    PullState pullState(uint32_t pin)const override{return valid(pin) && !s->adcOwns(slot-3,pin) && lq_sam_pio_pad(&s->pio[slot-3],pin).pullup?PullState::Up:PullState::None;}
    bool pinAnalog(uint32_t pin,double& volts,double& ohms)const override{
        if(!valid(pin))return false;
        if(isOutputEnabled(pin)){volts=outputLevel(pin)?supply:0;ohms=driveOhms;return true;}
        if(pullState(pin)==PullState::Up){volts=supply;ohms=pullOhms;return true;}return false;
    }
    void pinStates(std::span<const uint32_t> bits,std::span<uint8_t> out)const override{
        QemuModule::pinStates(bits,out);
        for(size_t i=0;i<bits.size() && i<out.size();++i){double v=0,r=0;if(pinAnalog(bits[i],v,r))out[i]|=kPinAnalog;}
    }
    void setInputVoltageAt(uint32_t pin,double voltage,uint64_t at)override{
        if(!valid(pin) || !std::isfinite(voltage))throw std::runtime_error("invalid SAM electrical input");
        const auto p=slot-3;s->voltage[p][pin]=voltage;s->stamps[p][pin]=at;s->pending[p]|=1u<<pin;
    }
    void setInputLevelAt(uint32_t pin,bool high,uint64_t at)override{setInputVoltageAt(pin,high?supply:0,at);}
    void setInputLevel(uint32_t pin,bool high)override{setInputLevelAt(pin,high,s->accepted);}
    bool drainMonitorByte(bool tx,uint8_t& out)override{
        return slot==10 && s->uartMonitor[tx?1:0].pop(out);
    }
    void beginMonitorDrain(bool tx)override{if(slot==10)s->uartMonitor[tx?1:0].beginDrain();}
    void endMonitorDrain(bool tx,bool commit)override{
        if(slot==10){auto& queue=s->uartMonitor[tx?1:0];if(commit)queue.commitDrain();else queue.rollbackDrain();}
    }
    size_t injectRxBytes(const uint8_t*,size_t)override{
        if(slot==10)throw std::runtime_error("SAM UART monitor receive injection is unavailable; connect an electrical source");
        return 0;
    }
    uint64_t nextWakeupDelayNs(uint64_t now)const override{
        if(slot==10 && s->active){uint64_t due;if(!lq_sam_uart_deadline(&s->uart,&due))throw std::runtime_error("SAM UART deadline overflow");return due==UINT64_MAX?kNoWakeup:due>now?due-now:0;}
        if(slot==9 && s->active){const auto due=lq_sam_adc_deadline(&s->adc);return due==UINT64_MAX?kNoWakeup:due>now?due-now:0;}
        if(slot || !s->active || s->planned)return kNoWakeup;
        const auto due=lq_sam_pmc_deadline(&s->clock);return due==UINT64_MAX?kNoWakeup:due>now?due-now:0;
    }
    void onWakeup(uint64_t at)override{
        if(!slot && s->active){s->stage(at);s->planned=true;}
        if(slot==9 && s->active && !lq_sam_adc_advance(&s->adc,at))throw std::runtime_error("SAM ADC wakeup time refused");
        if(slot==10 && s->active){auto next=s->uart;if(!lq_sam_uart_advance(&next,at))throw std::runtime_error("SAM UART wakeup time refused");s->commitUart(next);}
    }
};
class Adapter final:public IMcuAdapter,public CheckedClockSource,public CheckedAcceptedInputs,
                    public CheckedFirmwareProfile,public CheckedIrqSource {
    std::vector<uint8_t> descriptor;std::vector<MemoryRegion> regions;std::vector<PinMapping> pins;
    std::function<void(const CheckedSam3xAccess&)> observer;mutable std::weak_ptr<Signals> state;
    bool usbProfile=false,adcProfile=false,uartProfile=false;
public:
    Adapter(std::span<const uint8_t> image,std::function<void(const CheckedSam3xAccess&)> f):descriptor(image.begin(),image.end()),observer(std::move(f)){
        LqChipView view{};LqChipCpuConfig cpu{};
        if(!lq_chip_open(&view,image.data(),image.size()) || !lq_chip_cpu_config(image.data(),image.size(),&cpu) ||
           cpu.format!=3 || std::string(cpu.model)!="cortex-m3" || std::string(cpu.architecture)!="armv7m" ||
           cpu.reset_hz!=4000000 || cpu.external_irqs!=45 || cpu.priority_bits!=4)
            throw std::runtime_error("unsupported SAM PMC/PIO CPU descriptor");
        const std::string name=lq_chip_name(&view);uartProfile=name=="sam3x8e-pio-clock-usb-adc-uart";
        adcProfile=uartProfile || name=="sam3x8e-pio-clock-usb-adc";usbProfile=adcProfile || name=="sam3x8e-pio-clock-usb";
        const unsigned count=uartProfile?11:adcProfile?10:usbProfile?9:8,irqCount=uartProfile?8:adcProfile?7:usbProfile?6:5;
        if((name!="sam3x8e-pio-clock" && !usbProfile) || lq_chip_count(&view,LQ_CHIP_PERIPHERAL)!=count ||
           lq_chip_count(&view,LQ_CHIP_MEMORY)!=4 || lq_chip_count(&view,LQ_CHIP_CLOCK)!=1 || lq_chip_count(&view,LQ_CHIP_IRQ)!=irqCount)
            throw std::runtime_error("unsupported SAM peripheral profile");
        for(auto section:{LQ_CHIP_DMA,LQ_CHIP_PIN,LQ_CHIP_REGISTER,LQ_CHIP_PARAMETER})if(lq_chip_count(&view,section))throw std::runtime_error("unsupported SAM descriptor extension");
        const auto* clk=lq_chip_record(&view,LQ_CHIP_CLOCK,0);
        if(std::string(lq_chip_string(&view,lq_chip_word(clk,0)))!="CPU" || lq_chip_word(clk,1)!=UINT32_MAX || lq_chip_word(clk,2)!=4000000 || lq_chip_word(clk,3)!=1 || lq_chip_word(clk,4)!=1)throw std::runtime_error("unsupported SAM oscillator profile");
        unsigned found=0;
        for(unsigned i=0;i<4;++i){const auto* r=lq_chip_record(&view,LQ_CHIP_MEMORY,i);
            const auto base=lq_chip_word(r,1),size=lq_chip_word(r,2),access=lq_chip_word(r,3),kind=lq_chip_word(r,4),alias=lq_chip_word(r,5);
            unsigned bit=0;
            if(base==0x80000 && size==0x80000 && access==5 && kind==3 && alias==UINT32_MAX)bit=1;
            if(base==0 && size==0x40000 && access==5 && kind==4 && alias<4){const auto* target=lq_chip_record(&view,LQ_CHIP_MEMORY,alias);if(lq_chip_word(target,1)==0x80000)bit=2;}
            if(base==0x20070000 && size==0x10000 && access==7 && kind==1 && alias==UINT32_MAX)bit=4;
            if(base==0x20080000 && size==0x8000 && access==7 && kind==1 && alias==UINT32_MAX)bit=8;
            if(!bit || (found&bit))throw std::runtime_error("unsupported SAM memory profile");found|=bit;
        }
        if(found!=15)throw std::runtime_error("incomplete SAM memory profile");
        std::array<unsigned,11> peripheralIndices{};
        for(unsigned n=0;n<count;++n){const auto& shape=shapes[n];bool matched=false;
            const char* version=uartProfile && n==0?"bootstrap-usb-adc-uart":adcProfile && n==0?"bootstrap-usb-adc":usbProfile && n==0?"bootstrap-usb":usbProfile && n>=3 && n<=6?"digital-mux":shape.version;
            for(unsigned i=0;i<count;++i){const auto* r=lq_chip_record(&view,LQ_CHIP_PERIPHERAL,i);
                if(std::string(lq_chip_string(&view,lq_chip_word(r,0)))!=shape.name)continue;
                if(matched || std::string(lq_chip_string(&view,lq_chip_word(r,1)))!=shape.ip || std::string(lq_chip_string(&view,lq_chip_word(r,2)))!=version ||
                   lq_chip_word(r,3)!=shape.base || lq_chip_word(r,4)!=shape.size || lq_chip_word(r,5)!=0)throw std::runtime_error("unsupported SAM peripheral layout");
                matched=true;peripheralIndices[n]=i;
            }
            if(!matched)throw std::runtime_error("missing SAM peripheral");regions.push_back({shape.base,shape.base+shape.size-1,shape.kind,shape.index});
        }
        unsigned irqMask=0;
        for(unsigned i=0;i<irqCount;++i){const auto* r=lq_chip_record(&view,LQ_CHIP_IRQ,i);const auto owner=lq_chip_word(r,0),line=lq_chip_word(r,1);unsigned bit=0;
            if(owner==peripheralIndices[0] && line==5)bit=1;
            for(unsigned p=0;p<4;++p)if(owner==peripheralIndices[3+p] && line==11+p)bit=2u<<p;
            if(usbProfile && owner==peripheralIndices[8] && line==40)bit=32;
            if(adcProfile && owner==peripheralIndices[9] && line==37)bit=64;
            if(uartProfile && owner==peripheralIndices[10] && line==8)bit=128;
            if(!bit || (irqMask&bit))throw std::runtime_error("unsupported SAM IRQ routing");irqMask|=bit;
        }
        for(unsigned p=0;p<4;++p)for(unsigned b=0;b<32;++b)if(masks[p]&(1u<<b))pins.push_back({std::string("P")+char('A'+p)+std::to_string(b),ModuleKind::Gpio,p,b});
    }
    const char* chipId()const override{return "checked-sam3x8e-pio-clock";}
    QemuLaunchSpec buildLaunchArgs(std::string_view)const override{throw std::runtime_error("SAM profile requires checked backend");}
    std::span<const MemoryRegion> memoryRegions()const override{return regions;}
    std::span<const PinMapping> pinMap()const override{return pins;}
    std::vector<std::unique_ptr<QemuModule>> createModules()const override{
        if(!state.expired())throw std::runtime_error("SAM adapter already owns modules");
        auto s=std::make_shared<Signals>(observer,usbProfile,adcProfile,uartProfile);std::vector<std::unique_ptr<QemuModule>> modules;
        for(unsigned n=0;n<(uartProfile?11u:adcProfile?10u:usbProfile?9u:8u);++n)modules.push_back(std::make_unique<Module>(s,n));state=s;return modules;
    }
    bool acceptsCheckedDescriptor(std::span<const uint8_t> image)const override{return std::equal(image.begin(),image.end(),descriptor.begin(),descriptor.end());}
    bool requiresCheckedClock()const override{return true;}
    void startClock(uint64_t origin)override{
        auto s=state.lock();if(!s || s->active)throw std::runtime_error("SAM clock epoch is absent or already active");
        if(s->uartProfile)lq_sam_pmc_init_uart(&s->clock,origin);else if(s->adcProfile)lq_sam_pmc_init_adc(&s->clock,origin);else if(s->usbProfile)lq_sam_pmc_init_usb(&s->clock,origin);else lq_sam_pmc_init(&s->clock,origin);
        if(!lq_sam_adc_init(&s->adc,origin,3300000) || !lq_sam_adc_clock(&s->adc,false,s->clock.hz,origin))throw std::runtime_error("SAM ADC reset refused");
        if(!lq_sam_uart_init(&s->uart,origin,s->clock.hz))throw std::runtime_error("SAM UART reset refused");
        for(auto& queue:s->uartMonitor)queue.clear();
        lq_sam_uotghs_init(&s->usb);for(auto& p:s->pio)lq_sam_pio_reset(&p);
        s->fmr={};s->wdWritten=false;s->wdmr=0x3fff2fff;s->planned=s->prepared=false;s->accepted=origin;s->observed=false;s->active=true;
    }
    bool clockBoundaryPending()const override{auto s=state.lock();return s && s->active && s->planned;}
    std::optional<Request> prepareClock(uint64_t at)override{
        auto s=state.lock();if(!s || !s->active || !s->planned)return {};
        if(s->prepared)throw std::runtime_error("SAM clock transaction already prepared");
        s->stage(at);Signals::flashRate(s->candidate.hz,s->fmr);
        if(s->adcProfile){s->adcCandidate=s->adc;if(!lq_sam_adc_clock(&s->adcCandidate,(s->candidate.pcsr1&0x20)!=0,s->candidate.hz,at))throw std::runtime_error("SAM ADC active clock change is not implemented");}
        if(s->uartProfile){s->uartCandidate=s->uart;if(!lq_sam_uart_clock(&s->uartCandidate,(s->candidate.pcsr&0x100)!=0,s->candidate.hz,at))throw std::runtime_error("SAM UART clock change refused");s->reserveUart(s->uartCandidate);}
        s->prepared=true;s->preparedAt=at;
        return Request{++s->token,s->candidate.hz,s->candidate.hz!=s->clock.hz};
    }
    void finishClock(uint64_t token,bool success)override{
        auto s=state.lock();if(!s || !s->prepared || token!=s->token)throw std::runtime_error("SAM clock transaction token mismatch");
        if(success){const bool changed=s->clock.hz!=s->candidate.hz;s->clock=s->candidate;
            if(s->adcProfile)s->adc=s->adcCandidate;
            if(s->uartProfile)s->commitUart(s->uartCandidate);
            for(unsigned p=0;p<4;++p){lq_sam_pio_clock(&s->pio[p],(s->clock.pcsr&(1u<<(11+p)))!=0);lq_sam_pio_sample(&s->pio[p],s->pads[p]);}
            if(s->usbProfile)lq_sam_uotghs_clock(&s->usb,(s->clock.pcsr1&0x100)!=0,lq_sam_pmc_utmi_ready(&s->clock),lq_sam_pmc_usb_hz(&s->clock)==48000000);
            if(changed)s->note(s->preparedAt,UINT32_MAX,uint32_t(s->clock.hz),true);
        }
        s->prepared=s->planned=false;
    }
    void stopClock()override{if(auto s=state.lock()){s->active=s->planned=s->prepared=false;}}
    bool usesAcceptedInputs()const override{return true;}
    bool acceptInputs(uint64_t at)override{
        auto s=state.lock();if(!s)return false;if(s->observed && at<s->accepted)throw std::runtime_error("SAM electrical input time moved backwards");
        bool changed=false;
        for(unsigned p=0;p<4;++p){const auto before=s->pio[p].isr;const auto pads=s->pads[p];
            for(unsigned b=0;b<32;++b)if((s->pending[p]&(1u<<b)) && s->stamps[p][b]<=at){
                s->acceptedVoltage[p][b]=s->voltage[p][b];
                if(s->voltage[p][b]>=supply/2)s->pads[p]|=1u<<b;else s->pads[p]&=~(1u<<b);s->pending[p]&=~(1u<<b);
            }
            lq_sam_pio_sample(&s->pio[p],s->pads[p]);changed|=pads!=s->pads[p] || before!=s->pio[p].isr;
        }
        if(s->adcProfile){
            std::array<uint32_t,15> uv{};
            for(unsigned ch=0;ch<15;++ch)uv[ch]=uint32_t(std::llround(std::clamp(s->acceptedVoltage[adcPort[ch]][adcBit[ch]],0.0,supply)*1000000));
            const auto status=s->adc.status;
            if(!lq_sam_adc_inputs_at(&s->adc,uv.data(),at))throw std::runtime_error("SAM ADC accepted input time refused");
            changed|=status!=s->adc.status;
        }
        if(s->uartProfile && s->active){
            auto next=s->uart;const auto before=lq_sam_uart_irq(&s->uart);
            if(!lq_sam_uart_input(&next,s->uartMux(0,8),(s->pads[0]&0x100)!=0,at))throw std::runtime_error("SAM UART accepted input time refused");
            s->commitUart(next);
            changed|=before!=lq_sam_uart_irq(&s->uart);
        }
        s->accepted=at;s->observed=true;return changed;
    }
    std::vector<CheckedIrq> sampleCheckedIrqs(uint64_t)override{
        auto s=state.lock();if(!s || !s->active)return {};std::vector<CheckedIrq> changes{{5,lq_sam_pmc_irq(&s->clock)}};
        for(unsigned p=0;p<4;++p)changes.push_back({11+p,lq_sam_pio_irq(&s->pio[p])});
        if(s->usbProfile)changes.push_back({40,lq_sam_uotghs_irq(&s->usb)});
        if(s->adcProfile)changes.push_back({37,lq_sam_adc_irq(&s->adc)});
        if(s->uartProfile)changes.push_back({8,lq_sam_uart_irq(&s->uart)});return changes;
    }
};
}
std::unique_ptr<IMcuAdapter> makeCheckedSam3xAdapter(std::span<const uint8_t> descriptor,std::function<void(const CheckedSam3xAccess&)> observer){return std::make_unique<Adapter>(descriptor,std::move(observer));}
}
