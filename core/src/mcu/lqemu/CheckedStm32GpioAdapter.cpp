// SPDX-License-Identifier: GPL-3.0-or-later
#include "CheckedStm32GpioAdapter.hpp"
#include "CheckedPeripheralAccess.hpp"
#include "CheckedStm32RccAdapter.hpp"
#include "CheckedStm32ClockAdapter.hpp"
#include "CheckedStm32TimerAdapter.hpp"
#include "CheckedStm32PwmAdapter.hpp"
#include "CheckedStm32CaptureAdapter.hpp"
#include "CheckedStm32UsartAdapter.hpp"
#include "CheckedStm32DmaAdapter.hpp"
#include "CheckedMemoryBus.hpp"
#include "CheckedFirmwareProfile.hpp"
#include "CheckedAcceptedInputs.hpp"
#include "CheckedTimedModule.hpp"
#include "CheckedSubwordModule.hpp"
#include "CheckedClockSource.hpp"
#include "CheckedIrqSource.hpp"
#include "lqemu/chip.h"
#include "lqemu/chip_cpu.h"
#include "lqemu/st_gpio.h"
#include "lqemu/st_exti.h"
#include "lqemu/st_rcc.h"
#include "lqemu/st_rcc_clock.h"
#include "lqemu/st_timer.h"
#include "lqemu/st_timer_link.h"
#include "lqemu/st_usart.h"
#include "lqemu/st_dma.h"
#include "lqemu/st_clock_control.h"
#include "lasecsimul/mcu_abi.h"
#include <array>
#include <map>
#include <set>
#include <stdexcept>
namespace lasecsimul::mcu::lqemu {
namespace {
struct Port { uint32_t index,base,size;LqStGpioConfig reset; };
struct Signals {
    CheckedPeripheralGuard access;
    std::array<LqStGpio,9> gpio{};LqStExti exti{};LqStRcc rcc{};std::array<bool,7> published{};
    std::array<std::array<LqStTimerOutput,16>,9> af{};
    bool inputsDirty=true,irqDirty=true,captureDirty=true,withRcc=false,withAf=false;
    virtual ~Signals()=default;virtual void refreshAf() {}
};
struct TimerConfig {uint32_t base,size,index,bits,gate,irq,owner;};
struct AfRoute {uint32_t port,pin,af,timer,channel;};
struct TimerState {LqStTimer* data;TimerConfig config;bool published=false;LqStTimer& model(){return *data;}const LqStTimer& model() const{return *data;}};
struct UsartConfig {uint32_t base,size,index,gate,irq,owner;};
struct UsartRoute {uint32_t port,pin,af,slot;bool tx;};
struct UsartState {LqStUsart model{};UsartConfig config;bool published=false;};
struct DmaConfig {uint32_t base,size,index,gate,sramBase,sramSize,flashBase,flashSize;std::array<uint32_t,8> irqs{};uint32_t owner=0;bool peripheral=false;};
struct DmaState {LqStDma model{};DmaConfig config;std::array<bool,8> published{};};
struct DmaRoute {size_t dma,usart;unsigned stream,channel;bool tx;};
struct ClockSignals:Signals {
    LqStTimerLink link{},candidateLink{};std::vector<LqStTimerRoute> links;
    LqStRccClock clock{},candidate{};LqStRccEffects effects{};
    std::vector<TimerState> timers;std::vector<LqStTimer> candidateTimers;
    std::vector<AfRoute> routes;
    std::vector<UsartState> usarts;std::vector<LqStUsart> candidateUsarts;std::vector<UsartRoute> usartRoutes;
    CheckedMemoryBus memory;std::vector<DmaState> dmas;std::vector<LqStDma> candidateDmas;
    std::vector<DmaRoute> dmaRoutes;
    bool withControls=false;LqStClockControl controls{},candidateControls{};
    bool planned=false,prepared=false,irqPublished=false,stopped=false;uint64_t token=0;
    explicit ClockSignals(LqStRccClockConfig config,uint32_t mask=0,uint32_t ahb=0){if(!lq_st_rcc_clock_init_devices(&clock,config,mask,ahb))throw std::runtime_error("invalid RCC clock configuration");rcc=clock.gates;}
    static bool reachable(const DmaConfig& c,uint32_t a,unsigned size,bool write){
        const uint64_t end=uint64_t(a)+size;
        return (a>=c.sramBase && end<=uint64_t(c.sramBase)+c.sramSize) || (!write && a>=c.flashBase && end<=uint64_t(c.flashBase)+c.flashSize);
    }
    bool usartDmaSelected(size_t slot,bool tx) const {for(const auto& r:dmaRoutes)if(r.usart==slot && r.tx==tx)return true;return false;}
    void syncDmaRequests(){for(size_t i=0;i<dmas.size();++i){std::array<uint8_t,8> levels{};
        for(const auto& r:dmaRoutes)if(r.dma==i && lq_st_usart_dma_request(&usarts[r.usart].model,r.tx))levels[r.stream]|=static_cast<uint8_t>(1u<<r.channel);
        if(!lq_st_dma_requests(&dmas[i].model,levels.data()))throw std::logic_error("invalid DMA request snapshot");
    }}
    bool peripheralDma(size_t slot,unsigned stream,unsigned channel,uint32_t a,unsigned size,uint32_t& value,uint64_t at,bool write){
        for(const auto& r:dmaRoutes)if(r.dma==slot && r.stream==stream && r.channel==channel && r.tx==write && a==usarts[r.usart].config.base+4){
            auto& u=usarts[r.usart].model;const bool ok=write?lq_st_usart_dma_write(&u,size,value,at):lq_st_usart_dma_read(&u,size,at,&value);
            if(ok)irqDirty=captureDirty=true;return ok;
        }return false;
    }
    struct DmaAccess {ClockSignals& signals;const DmaConfig& config;size_t slot;};
    void advanceDma(uint64_t at){memory.guardAccess(true);for(size_t i=0;i<dmas.size();++i){auto& d=dmas[i];DmaAccess access{*this,d.config,i};
        const LqStDmaBus bus{&access,
            [](void* p,uint32_t a,unsigned size,uint32_t* value,uint64_t){auto& x=*static_cast<DmaAccess*>(p);return reachable(x.config,a,size,false) && x.signals.memory.read(a,size,*value)==LQ_MEM_OK;},
            [](void* p,uint32_t a,unsigned size,uint32_t value,uint64_t){auto& x=*static_cast<DmaAccess*>(p);return reachable(x.config,a,size,true) && x.signals.memory.write(a,size,value)==LQ_MEM_OK;},
            [](void* p,unsigned stream,unsigned channel,uint32_t a,unsigned size,uint32_t* value,uint64_t at){auto& x=*static_cast<DmaAccess*>(p);return x.signals.peripheralDma(x.slot,stream,channel,a,size,*value,at,false);},
            [](void* p,unsigned stream,unsigned channel,uint32_t a,unsigned size,uint32_t value,uint64_t at){auto& x=*static_cast<DmaAccess*>(p);return x.signals.peripheralDma(x.slot,stream,channel,a,size,value,at,true);}};
        if(!lq_st_dma_advance(&d.model,at,bus))throw std::runtime_error("DMA deadline skipped or invalid bus state");
        irqDirty=true;
    }
        if(!dmaRoutes.empty()){
            for(auto& u:usarts)if(!lq_st_usart_advance(&u.model,at))throw std::runtime_error("USART DMA clock cannot advance");
            syncDmaRequests();refreshAf();
        }
    }
    bool linked() const {return !links.empty();}
    void initLink(uint64_t origin){
        std::array<unsigned,LQ_ST_TIMER_LINK_MAX> bits{};for(size_t i=0;i<timers.size();++i)bits[i]=timers[i].config.bits;
        LqStTimerLink next{};if(!lq_st_timer_link_init(&next,static_cast<unsigned>(timers.size()),bits.data(),origin,16000000,1))throw std::runtime_error("invalid timer link initialization");
        for(const auto& r:links)if(!lq_st_timer_link_route(&next,r.source,r.target,r.input))throw std::runtime_error("invalid timer ITR wiring");
        link=next;
    }
    void advanceLink(uint64_t at){if(linked()){
        if(!lq_st_timer_link_advance(&link,at))throw std::runtime_error("timer link cannot advance/settle");
        refreshAf();irqDirty=true;
    }}
    void refreshAf() override {
        if(!withAf)return;
        for(auto& port:af)for(auto& pad:port)pad={false,false};
        for(const auto& r:routes){if(r.channel>=4)continue;const auto& g=gpio[r.port];
            if(((g.moder>>(2*r.pin))&3)==2 && ((g.afr[r.pin/8]>>(4*(r.pin%8)))&15)==r.af)
                af[r.port][r.pin]=lq_st_timer_output(&timers[r.timer].model(),r.channel);
        }
        for(const auto& r:usartRoutes)if(r.tx){const auto& g=gpio[r.port];
            if(((g.moder>>(2*r.pin))&3)==2 && ((g.afr[r.pin/8]>>(4*(r.pin%8)))&15)==r.af)
                af[r.port][r.pin]={lq_st_usart_tx_enabled(&usarts[r.slot].model),lq_st_usart_tx_level(&usarts[r.slot].model)};
        }
    }
};
class Module final:public QemuModule,public CheckedTimedModule,public CheckedSubwordModule {
    std::shared_ptr<Signals> m_signals;LqStGpio& m_gpio;
    LqStGpioPad pad(uint32_t bit) const {
        auto p=lq_st_gpio_pad(&m_gpio,bit);
        if(bit<16 && m_signals->withAf && ((m_gpio.moder>>(2*bit))&3)==2){
            const auto source=m_signals->af[index()][bit];p.high=source.high;
            p.enabled=source.enabled && !(((m_gpio.otyper>>bit)&1) && p.high);
        }
        return p;
    }
public:
    Module(const Port& p,std::shared_ptr<Signals> signals):QemuModule(ModuleKind::Gpio,p.index,p.base,uint64_t(p.base)+p.size-1),m_signals(std::move(signals)),m_gpio(m_signals->gpio[p.index]){lq_st_gpio_init(&m_gpio,p.reset);}
    void reset() override {m_signals->access.beforeMutation();lq_st_gpio_reset(&m_gpio);m_signals->inputsDirty=m_signals->captureDirty=true;}
    uint64_t readRegister(uint64_t a) override {
        if(!owns(a) || a%4 || a-memStart()>0x24)throw std::runtime_error("STM32 GPIO read outside implemented registers");
        if(m_signals->withRcc && !lq_st_rcc_gpio_access(&m_signals->rcc,index()))return 0;
        uint32_t v;if(!owns(a) || !lq_st_gpio_read(&m_gpio,static_cast<uint32_t>(a-memStart()),4,&v))throw std::runtime_error("STM32 GPIO read outside implemented registers");return v;
    }
    bool supportsCheckedWidth(uint64_t a,unsigned size,bool) const override {
        if(size!=1 && size!=2 && size!=4)return false;
        if(a<memStart() || a>memEnd() || size-1>memEnd()-a || a%size)return false;
        const uint32_t offset=static_cast<uint32_t>(a-memStart());
        if(offset>0x27)return false;
        if((offset&~3u)==0x1c && size!=4)return false; // LCKR is word-only.
        return true;
    }
    uint32_t readCheckedWidth(uint64_t a,unsigned size,uint64_t) override {
        if(!supportsCheckedWidth(a,size,false))throw std::runtime_error("invalid checked STM32 GPIO read width");
        const uint32_t offset=static_cast<uint32_t>(a-memStart());
        if(offset==0x1c)m_signals->access.beforeMutation(); // LCKR reads advance its key sequence.
        if(m_signals->withRcc && !lq_st_rcc_gpio_access(&m_signals->rcc,index()))return 0;
        uint32_t value=0;if(!lq_st_gpio_read(&m_gpio,offset,size,&value))throw std::runtime_error("STM32 GPIO read outside implemented registers");return value;
    }
    uint64_t readCheckedAt(uint64_t a,uint64_t at) override {return readCheckedWidth(a,4,at);}
    std::optional<uint32_t> previewCheckedReadWidth(uint64_t a,unsigned size,uint64_t) override {
        if(!supportsCheckedWidth(a,size,false))return std::nullopt;
        if(m_signals->withRcc && !lq_st_rcc_gpio_access(&m_signals->rcc,index()))return 0;
        LqStGpio preview=m_gpio;uint32_t value=0;
        if(!lq_st_gpio_read(&preview,static_cast<uint32_t>(a-memStart()),size,&value))return std::nullopt;
        return value;
    }
    void writeCheckedWidth(uint64_t a,uint32_t value,unsigned size,uint64_t) override {
        if(!supportsCheckedWidth(a,size,true))throw std::runtime_error("invalid checked STM32 GPIO write width");
        m_signals->access.beforeMutation();
        if(m_signals->withRcc && !lq_st_rcc_gpio_access(&m_signals->rcc,index()))return;
        if(!lq_st_gpio_write(&m_gpio,static_cast<uint32_t>(a-memStart()),size,value))throw std::runtime_error("STM32 GPIO write outside implemented registers");
        if(m_signals->withAf)m_signals->refreshAf();
        m_signals->inputsDirty=m_signals->captureDirty=true;
    }
    void writeRegister(uint64_t a,uint64_t v) override {m_signals->access.beforeMutation();
        if(!owns(a) || a%4 || a-memStart()>0x24)throw std::runtime_error("STM32 GPIO write outside implemented registers");
        if(m_signals->withRcc && !lq_st_rcc_gpio_access(&m_signals->rcc,index()))return;
        if(!owns(a) || !lq_st_gpio_write(&m_gpio,static_cast<uint32_t>(a-memStart()),4,static_cast<uint32_t>(v)))throw std::runtime_error("STM32 GPIO write outside implemented registers");
        if(m_signals->withAf)m_signals->refreshAf();
        m_signals->inputsDirty=m_signals->captureDirty=true;
    }
    bool isOutputEnabled(uint32_t bit) const override {return pad(bit).enabled;}
    bool outputLevel(uint32_t bit) const override {return pad(bit).high;}
    PullState pullState(uint32_t bit) const override {const unsigned p=lq_st_gpio_pad(&m_gpio,bit).pull;return p==1?PullState::Up:p==2?PullState::Down:PullState::None;}
    void setInputLevel(uint32_t bit,bool v) override {if(bit<16 && ((m_gpio.pads&(1u<<bit))!=0)!=v)m_signals->access.beforeMutation();const auto old=m_gpio.pads;lq_st_gpio_input(&m_gpio,bit,v);if(old!=m_gpio.pads)m_signals->inputsDirty=m_signals->captureDirty=true;}
};
struct Block {uint32_t base=0,size=0;};
class ExtiModule final:public QemuModule {
    std::shared_ptr<Signals> m_signals;bool m_route;
public:
    ExtiModule(Block b,bool route,std::shared_ptr<Signals> signals):QemuModule(ModuleKind::IoMux,route?0:1,b.base,uint64_t(b.base)+b.size-1),m_signals(std::move(signals)),m_route(route){}
    void reset() override {m_signals->access.beforeMutation();lq_st_exti_reset(&m_signals->exti);m_signals->inputsDirty=true;m_signals->irqDirty=true;}
    uint64_t readRegister(uint64_t address) override {
        if(m_route && (!owns(address) || address%4 || address-memStart()<8 || address-memStart()>20))throw std::runtime_error("unsupported checked SYSCFG read");
        if(m_route && m_signals->withRcc && !lq_st_rcc_syscfg_access(&m_signals->rcc))return 0;
        uint32_t value;auto& e=m_signals->exti;
        if(!owns(address) || !(m_route?lq_st_exti_route_read(&e,static_cast<uint32_t>(address-memStart()),&value):lq_st_exti_read(&e,static_cast<uint32_t>(address-memStart()),&value)))throw std::runtime_error("unsupported checked SYSCFG/EXTI read");return value;
    }
    void writeRegister(uint64_t address,uint64_t value) override {m_signals->access.beforeMutation();
        if(m_route && (!owns(address) || address%4 || address-memStart()<8 || address-memStart()>20))throw std::runtime_error("unsupported checked SYSCFG write");
        if(m_route && m_signals->withRcc && !lq_st_rcc_syscfg_access(&m_signals->rcc))return;
        auto& e=m_signals->exti;
        if(!owns(address) || !(m_route?lq_st_exti_route_write(&e,static_cast<uint32_t>(address-memStart()),static_cast<uint32_t>(value)):lq_st_exti_write(&e,static_cast<uint32_t>(address-memStart()),static_cast<uint32_t>(value))))throw std::runtime_error("unsupported checked SYSCFG/EXTI write (GPIO interrupts only)");
        m_signals->irqDirty=true;
    }
};
class RccModule final:public QemuModule {
    std::shared_ptr<Signals> m_signals;
    uint32_t m_gpioMask,m_fixedBits;
public:
    RccModule(Block b,std::shared_ptr<Signals> signals,uint32_t mask,uint32_t fixed):QemuModule(ModuleKind::Reset,0,b.base,uint64_t(b.base)+b.size-1),m_signals(std::move(signals)),m_gpioMask(mask),m_fixedBits(fixed){}
    void reset() override {m_signals->access.beforeMutation();if(!lq_st_rcc_init_devices(&m_signals->rcc,16000000,m_gpioMask,m_fixedBits))throw std::logic_error("RCC reset failed");}
    uint64_t readRegister(uint64_t a) override {uint32_t value;if(!owns(a) || !lq_st_rcc_read(&m_signals->rcc,static_cast<uint32_t>(a-memStart()),&value))throw std::runtime_error("unsupported checked RCC read");return value;}
    void writeRegister(uint64_t a,uint64_t value) override {m_signals->access.beforeMutation();
        LqStRccEffects effects{};
        if(!owns(a) || !lq_st_rcc_write_devices(&m_signals->rcc,static_cast<uint32_t>(a-memStart()),static_cast<uint32_t>(value),&effects,m_gpioMask,m_fixedBits))throw std::runtime_error("unsupported checked RCC clock/peripheral change");
        for(unsigned i=0;i<9;++i)if((effects.gpio_reset>>i)&1)lq_st_gpio_reset(&m_signals->gpio[i]);
        if(effects.syscfg_reset)lq_st_exti_route_reset(&m_signals->exti);
        m_signals->inputsDirty=true;m_signals->irqDirty=true;
    }
};
class ClockModule final:public QemuModule {
    std::shared_ptr<ClockSignals> m_signals;
public:
    ClockModule(Block b,std::shared_ptr<ClockSignals> signals):QemuModule(ModuleKind::Reset,0,b.base,uint64_t(b.base)+b.size-1),m_signals(std::move(signals)){}
    void reset() override {m_signals->access.beforeMutation();
        auto& s=*m_signals;const auto config=s.clock.config;
        if(!lq_st_rcc_clock_init_devices(&s.clock,config,s.clock.apb1_supported,s.clock.ahb1_supported))throw std::logic_error("RCC clock reset failed");
        s.rcc=s.clock.gates;if(s.withControls && !lq_st_clock_control_init(&s.controls,s.controls.config))throw std::logic_error("FLASH/PWR clock reset failed");s.planned=s.prepared=s.irqPublished=s.stopped=false;s.irqDirty=true;
    }
    uint64_t readRegister(uint64_t a) override {
        uint32_t value;if(!owns(a) || !lq_st_rcc_clock_read(&m_signals->clock,static_cast<uint32_t>(a-memStart()),&value))throw std::runtime_error("unsupported checked RCC clock read");return value;
    }
    void writeRegister(uint64_t,uint64_t) override {throw std::logic_error("RCC clock write requires accepted timestamp");}
    void writeRegisterAt(uint64_t a,uint64_t v,uint64_t at) override {m_signals->access.beforeMutation();
        auto& s=*m_signals;s.advanceLink(at);s.advanceDma(at);
        if(s.planned || s.prepared)throw std::logic_error("overlapping RCC clock transaction");
        if(!owns(a) || !lq_st_rcc_clock_write(&s.clock,static_cast<uint32_t>(a-memStart()),static_cast<uint32_t>(v),at,&s.candidate,&s.effects))throw std::runtime_error("unsupported checked RCC clock/peripheral change");
        s.planned=true;
    }
    uint64_t nextWakeupDelayNs(uint64_t now) const override {
        if(m_signals->stopped)return kNoWakeup;
        const uint64_t next=lq_st_rcc_clock_next(&m_signals->clock);
        return next==UINT64_MAX?kNoWakeup:next>now?next-now:0;
    }
    void onWakeup(uint64_t at) override {m_signals->access.beforeMutation();
        if(m_signals->stopped)return;
        auto& s=*m_signals;if(s.planned || s.prepared)throw std::logic_error("RCC readiness during transaction");
        if(!lq_st_rcc_clock_advance(&s.clock,at))throw std::runtime_error("RCC readiness deadline overflow");
        s.irqDirty=true;
    }
};
/* Only RCC_CR is selected: its read has no side effects, so alias RMW is
 * one owned clock transaction. Other peripheral registers are not inferred. */
class RccBitBandModule final:public QemuModule {
    ClockModule m_target;uint32_t m_physical;
    unsigned bit(uint64_t a) const {if(!owns(a) || a%4)throw std::runtime_error("invalid RCC bit-band word");return static_cast<unsigned>((a-memStart())/4);}
public:
    RccBitBandModule(Block alias,Block target,std::shared_ptr<ClockSignals> s):QemuModule(ModuleKind::Reset,1,alias.base,uint64_t(alias.base)+alias.size-1),m_target(target,std::move(s)),m_physical(target.base){}
    void reset() override {} // An alias owns no register state.
    uint64_t readRegister(uint64_t a) override {return (m_target.readRegister(m_physical)>>bit(a))&1;}
    void writeRegister(uint64_t,uint64_t) override {throw std::logic_error("RCC bit-band write requires accepted time");}
    void writeRegisterAt(uint64_t a,uint64_t value,uint64_t at) override {const uint32_t mask=1u<<bit(a),current=static_cast<uint32_t>(m_target.readRegister(m_physical));m_target.writeRegisterAt(m_physical,(value&1)?current|mask:current&~mask,at);}
};
class ClockControlModule final:public QemuModule,public CheckedTimedModule,public CheckedSubwordModule {
    std::shared_ptr<ClockSignals> m_signals;bool m_power;
public:
    ClockControlModule(Block b,std::shared_ptr<ClockSignals> s,bool power):QemuModule(power?ModuleKind::Power:ModuleKind::Flash,0,b.base,uint64_t(b.base)+b.size-1),m_signals(std::move(s)),m_power(power){}
    void reset() override {m_signals->access.beforeMutation();auto& c=m_signals->controls;auto next=c;if(m_power)next.pwr_cr=0x8000;else next.flash_acr=0;
        if(!lq_st_clock_control_clock(&next,c.hclk_num,c.hclk_den,c.pwr_gate,c.pwr_reset,c.pll_on))throw std::logic_error("unsafe FLASH/PWR reset");c=next;}
    uint64_t readRegister(uint64_t a) override {uint32_t v;if(!owns(a) || !lq_st_clock_control_read(&m_signals->controls,m_power,static_cast<uint32_t>(a-memStart()),&v))throw std::runtime_error("unsupported checked FLASH/PWR clock read");return v;}
    uint64_t readCheckedAt(uint64_t a,uint64_t) override {return readRegister(a);}
    std::optional<uint64_t> previewCheckedReadAt(uint64_t a,uint64_t) override {return readRegister(a);}
    bool supportsCheckedWidth(uint64_t a,unsigned size,bool) const override {return !m_power && (size==1 || size==2 || size==4) && a>=memStart() && a+size<=memStart()+4 && a%size==0;}
    uint32_t readCheckedWidth(uint64_t a,unsigned size,uint64_t) override {if(!supportsCheckedWidth(a,size,false))throw std::runtime_error("invalid FLASH subword read");const uint32_t mask=size==4?UINT32_MAX:(1u<<(8*size))-1;return static_cast<uint32_t>(readRegister(memStart())>>((a-memStart())*8))&mask;}
    std::optional<uint32_t> previewCheckedReadWidth(uint64_t a,unsigned size,uint64_t) override {if(!supportsCheckedWidth(a,size,false))return std::nullopt;return readCheckedWidth(a,size,0);}
    void writeCheckedWidth(uint64_t a,uint32_t value,unsigned size,uint64_t at) override {if(!supportsCheckedWidth(a,size,true))throw std::runtime_error("invalid FLASH subword write");const unsigned shift=static_cast<unsigned>((a-memStart())*8);const uint32_t mask=(size==4?UINT32_MAX:(1u<<(8*size))-1)<<shift;
        const uint32_t current=static_cast<uint32_t>(readRegister(memStart()));writeRegisterAt(memStart(),(current&~mask)|((value<<shift)&mask),at);}
    void writeRegister(uint64_t,uint64_t) override {throw std::logic_error("FLASH/PWR write requires accepted time");}
    void writeRegisterAt(uint64_t a,uint64_t v,uint64_t) override {m_signals->access.beforeMutation();auto& s=*m_signals;
        if(s.planned || s.prepared)throw std::logic_error("FLASH/PWR write during RCC transaction");
        if(!owns(a) || !lq_st_clock_control_write(&s.controls,m_power,static_cast<uint32_t>(a-memStart()),static_cast<uint32_t>(v)))throw std::runtime_error("unsupported checked FLASH/PWR clock change");}
};
class TimerModule final:public QemuModule,public CheckedTimedModule {
    std::shared_ptr<ClockSignals> m_signals;size_t m_slot;
public:
    TimerModule(const TimerConfig& c,std::shared_ptr<ClockSignals> signals,size_t slot):QemuModule(ModuleKind::Timer,c.index,c.base,uint64_t(c.base)+c.size-1),m_signals(std::move(signals)),m_slot(slot){reset();}
    void reset() override {m_signals->access.beforeMutation();
        auto& state=m_signals->timers[m_slot];
        if(!lq_st_timer_init(&state.model(),state.config.bits,m_signals->clock.now,16000000,1))throw std::logic_error("timer reset failed");
        state.published=false;m_signals->irqDirty=true;
    }
    uint64_t readRegister(uint64_t) override {throw std::logic_error("timer read requires accepted timestamp");}
    uint64_t readCheckedAt(uint64_t a,uint64_t now) override {m_signals->access.beforeMutation();
        uint32_t value;auto& t=m_signals->timers[m_slot].model();
        if(!owns(a) || !(m_signals->linked()?lq_st_timer_link_read(&m_signals->link,static_cast<unsigned>(m_slot),static_cast<uint32_t>(a-memStart()),now,&value):lq_st_timer_read(&t,static_cast<uint32_t>(a-memStart()),now,&value)))throw std::runtime_error("unsupported checked timer read");
        m_signals->refreshAf();m_signals->irqDirty=true;return value;
    }
    void writeRegister(uint64_t,uint64_t) override {throw std::logic_error("timer write requires accepted timestamp");}
    void writeRegisterAt(uint64_t a,uint64_t value,uint64_t now) override {m_signals->access.beforeMutation();
        auto& t=m_signals->timers[m_slot].model();
        if(!owns(a) || !(m_signals->linked()?lq_st_timer_link_write(&m_signals->link,static_cast<unsigned>(m_slot),static_cast<uint32_t>(a-memStart()),static_cast<uint32_t>(value),now):lq_st_timer_write(&t,static_cast<uint32_t>(a-memStart()),static_cast<uint32_t>(value),now)))throw std::runtime_error("unsupported checked timer control");
        m_signals->refreshAf();m_signals->irqDirty=m_signals->captureDirty=true;
    }
    uint64_t nextWakeupDelayNs(uint64_t now) const override {
        if(m_signals->stopped)return kNoWakeup;
        if(m_signals->linked() && m_slot)return kNoWakeup;
        uint64_t due;if(!(m_signals->linked()?lq_st_timer_link_deadline(&m_signals->link,&due):lq_st_timer_deadline(&m_signals->timers[m_slot].model(),&due)))throw std::overflow_error("timer IRQ deadline overflow");
        return due==UINT64_MAX?kNoWakeup:due>now?due-now:0;
    }
    void onWakeup(uint64_t now) override {m_signals->access.beforeMutation();
        if(m_signals->stopped)return;
        if(m_signals->linked()){m_signals->advanceLink(now);return;}
        if(!lq_st_timer_advance(&m_signals->timers[m_slot].model(),now))throw std::overflow_error("timer advance overflow");
        m_signals->refreshAf();m_signals->irqDirty=true;
    }
};
class UsartModule final:public QemuModule,public CheckedTimedModule {
    std::shared_ptr<ClockSignals> m_signals;size_t m_slot;
public:
    UsartModule(const UsartConfig& c,std::shared_ptr<ClockSignals> s,size_t slot):QemuModule(ModuleKind::Usart,c.index,c.base,uint64_t(c.base)+c.size-1),m_signals(std::move(s)),m_slot(slot){reset();}
    void reset() override {m_signals->access.beforeMutation();auto& u=m_signals->usarts[m_slot];if(!lq_st_usart_init(&u.model,m_signals->clock.now,16000000,1))throw std::logic_error("USART reset failed");u.published=false;m_signals->irqDirty=true;}
    uint64_t readRegister(uint64_t a) override {
        // Core-only scheduling metadata, outside the guest register window.
        // Guest reads still go exclusively through readCheckedAt().
        if(a==memStart()+LSDN_USART_CORE_RX_BUSY)return m_signals->usarts[m_slot].model.rx_active;
        throw std::logic_error("USART read requires accepted timestamp");
    }
    uint64_t readCheckedAt(uint64_t a,uint64_t at) override {m_signals->access.beforeMutation();uint32_t value;
        if(!m_signals->dmaRoutes.empty())m_signals->advanceDma(at);
        if(!owns(a) || !lq_st_usart_read(&m_signals->usarts[m_slot].model,static_cast<uint32_t>(a-memStart()),at,&value))throw std::runtime_error("unsupported checked USART read");
        m_signals->syncDmaRequests();m_signals->irqDirty=true;return value;
    }
    void writeRegister(uint64_t,uint64_t) override {throw std::logic_error("USART write requires accepted timestamp");}
    void writeRegisterAt(uint64_t a,uint64_t value,uint64_t at) override {m_signals->access.beforeMutation();
        if(!m_signals->dmaRoutes.empty())m_signals->advanceDma(at);
        if(a==memStart()+20 && (((value&64) && !m_signals->usartDmaSelected(m_slot,false)) || ((value&128) && !m_signals->usartDmaSelected(m_slot,true))))throw std::runtime_error("unsupported checked USART control: DMA has no selected descriptor route");
        if(!owns(a) || value>UINT32_MAX || !lq_st_usart_write(&m_signals->usarts[m_slot].model,static_cast<uint32_t>(a-memStart()),static_cast<uint32_t>(value),at))throw std::runtime_error("unsupported checked USART control");
        m_signals->syncDmaRequests();m_signals->refreshAf();m_signals->irqDirty=m_signals->captureDirty=true;
    }
    uint64_t nextWakeupDelayNs(uint64_t now) const override {if(m_signals->stopped)return kNoWakeup;uint64_t due;
        if(!lq_st_usart_deadline(&m_signals->usarts[m_slot].model,&due))throw std::overflow_error("USART deadline overflow");
        return due==UINT64_MAX?kNoWakeup:due>now?due-now:0;
    }
    void onWakeup(uint64_t at) override {m_signals->access.beforeMutation();if(m_signals->stopped)return;
        if(!m_signals->dmaRoutes.empty())m_signals->advanceDma(at);
        if(!lq_st_usart_advance(&m_signals->usarts[m_slot].model,at))throw std::overflow_error("USART advance failed");
        m_signals->syncDmaRequests();m_signals->refreshAf();m_signals->irqDirty=true;
    }
};
class DmaModule final:public QemuModule,public CheckedTimedModule {
    std::shared_ptr<ClockSignals> m_signals;size_t m_slot;
public:
    DmaModule(const DmaConfig& c,std::shared_ptr<ClockSignals> s,size_t slot):QemuModule(ModuleKind::Dma,c.index,c.base,uint64_t(c.base)+c.size-1),m_signals(std::move(s)),m_slot(slot){reset();}
    void reset() override {m_signals->access.beforeMutation();auto& d=m_signals->dmas[m_slot];if(!lq_st_dma_init(&d.model,d.config.index,m_signals->clock.now,16000000,1))throw std::logic_error("DMA reset failed");d.published={};m_signals->irqDirty=true;}
    uint64_t readRegister(uint64_t) override {throw std::logic_error("DMA read requires accepted timestamp");}
    uint64_t readCheckedAt(uint64_t a,uint64_t at) override {m_signals->access.beforeMutation();m_signals->advanceDma(at);uint32_t value;
        if(!owns(a) || !lq_st_dma_read(&m_signals->dmas[m_slot].model,static_cast<uint32_t>(a-memStart()),&value))throw std::runtime_error("unsupported checked DMA register read");return value;}
    void writeRegister(uint64_t,uint64_t) override {throw std::logic_error("DMA write requires accepted timestamp");}
    void writeRegisterAt(uint64_t a,uint64_t value,uint64_t at) override {m_signals->access.beforeMutation();m_signals->advanceDma(at);
        if(a>=memStart()+16 && (a-memStart()-16)%24==0 && (value&1) && ((value>>6)&3)!=2 && !m_signals->dmas[m_slot].config.peripheral)throw std::runtime_error("DMA peripheral mode not selected");
        if(!owns(a) || value>UINT32_MAX || !lq_st_dma_write(&m_signals->dmas[m_slot].model,static_cast<uint32_t>(a-memStart()),static_cast<uint32_t>(value)))throw std::runtime_error("unsupported checked DMA configuration");m_signals->irqDirty=true;}
    uint64_t nextWakeupDelayNs(uint64_t now) const override {if(m_signals->stopped)return kNoWakeup;uint64_t due;
        if(!lq_st_dma_deadline(&m_signals->dmas[m_slot].model,&due))throw std::overflow_error("DMA deadline overflow");return due==UINT64_MAX?kNoWakeup:due>now?due-now:0;}
    void onWakeup(uint64_t at) override {m_signals->access.beforeMutation();if(!m_signals->stopped)m_signals->advanceDma(at);}
};
class Adapter:public IMcuAdapter,public CheckedIrqSource,public CheckedClockSource,public CheckedAcceptedInputs,public CheckedPeripheralAccess {
    std::string m_name;std::vector<Port> m_ports;std::vector<MemoryRegion> m_regions;std::vector<PinMapping> m_pins;
    bool m_withExti,m_withRcc;Block m_syscfg,m_exti,m_rcc;std::array<uint32_t,7> m_irqs{};mutable std::weak_ptr<Signals> m_signals;
    bool m_controls=false;Block m_flash,m_power,m_rccAlias;LqStClockControlConfig m_controlConfig{};std::string m_controlVersion;
    bool m_dynamic;LqStRccClockConfig m_clockConfig{};uint32_t m_clockIrq=0;mutable std::weak_ptr<ClockSignals> m_clockSignals;
    uint32_t m_fixedGpioMask=0x1ff,m_fixedAhbBits=1u<<20;
    std::vector<std::array<uint32_t,3>> m_linkTargets;std::vector<LqStTimerRoute> m_timerLinks;
    std::vector<TimerConfig> m_timers;uint32_t m_timerMask=0;
    bool m_withAf;std::vector<AfRoute> m_afRoutes;
    bool m_withCapture;
    std::vector<UsartConfig> m_usarts;std::vector<UsartRoute> m_usartRoutes;uint32_t m_usartMask=0;
    std::vector<DmaConfig> m_dmas;uint32_t m_dmaMask=0;
    std::vector<DmaRoute> m_dmaRoutes;
public:
    explicit Adapter(std::span<const uint8_t> descriptor,bool exti=false,bool rcc=false,bool dynamic=false,bool timers=false,bool af=false,bool capture=false,bool usarts=false,bool dma=false):m_withExti(exti),m_withRcc(rcc),m_dynamic(dynamic),m_withAf(af),m_withCapture(capture) {
        LqChipView view{};if(!lq_chip_open(&view,descriptor.data(),descriptor.size()))throw std::runtime_error("invalid GPIO chip descriptor");
        m_name=lq_chip_name(&view);std::set<unsigned> ports;
        for(uint32_t i=0;i<lq_chip_count(&view,LQ_CHIP_PERIPHERAL);++i){
            const auto* r=lq_chip_record(&view,LQ_CHIP_PERIPHERAL,i);
            if(std::string_view(lq_chip_string(&view,lq_chip_word(r,1)))!="st-gpio")continue;
            if(std::string_view(lq_chip_string(&view,lq_chip_word(r,2)))!="v1")throw std::runtime_error("unsupported STM32 GPIO IP version");
            std::map<std::string,uint32_t> args;
            for(uint32_t j=0;j<lq_chip_count(&view,LQ_CHIP_PARAMETER);++j){const auto* a=lq_chip_record(&view,LQ_CHIP_PARAMETER,j);
                if(lq_chip_word(a,0)==i && !args.emplace(lq_chip_string(&view,lq_chip_word(a,1)),lq_chip_word(a,2)).second)throw std::runtime_error("duplicate GPIO parameter");}
            if(!args.contains("port") || !args.contains("moder-reset") || !args.contains("pupdr-reset") || args.at("port")>8 || !ports.insert(args.at("port")).second)throw std::runtime_error("invalid GPIO reset/port parameters");
            Port port{args.at("port"),lq_chip_word(r,3),lq_chip_word(r,4),{args.at("moder-reset"),0,args.at("pupdr-reset")}};
            if(port.size<0x28 || port.base%4)throw std::runtime_error("invalid GPIO register range");
            port.reset.ospeedr=args.contains("ospeedr-reset")?args.at("ospeedr-reset"):port.index==0?0x0c000000u:port.index==1?0xc0u:0;
            m_regions.push_back({port.base,uint64_t(port.base)+port.size-1,ModuleKind::Gpio,port.index});m_ports.push_back(port);
        }
        if(m_ports.empty())throw std::runtime_error("descriptor has no STM32 GPIO v1 ports");
        if(m_withRcc){
            LqChipCpuConfig cpu{};if(!lq_chip_cpu_config(descriptor.data(),descriptor.size(),&cpu) || cpu.reset_hz!=16000000)throw std::runtime_error("RCC profile requires nominal HSI 16 MHz until native clock rebase");
            for(uint32_t i=0;i<lq_chip_count(&view,LQ_CHIP_PERIPHERAL);++i){const auto* r=lq_chip_record(&view,LQ_CHIP_PERIPHERAL,i);
                if(std::string_view(lq_chip_string(&view,lq_chip_word(r,1)))!="st-rcc")continue;
                if(m_rcc.size || std::string_view(lq_chip_string(&view,lq_chip_word(r,2)))!="f4")throw std::runtime_error("unsupported or duplicate RCC IP");
                m_rcc={lq_chip_word(r,3),lq_chip_word(r,4)};if(m_rcc.base%4 || m_rcc.size<0x48)throw std::runtime_error("invalid RCC range");
                if(!m_dynamic){
                    std::map<std::string,uint32_t> params;
                    for(uint32_t j=0;j<lq_chip_count(&view,LQ_CHIP_PARAMETER);++j){const auto* row=lq_chip_record(&view,LQ_CHIP_PARAMETER,j);
                        if(lq_chip_word(row,0)==i && !params.emplace(lq_chip_string(&view,lq_chip_word(row,1)),lq_chip_word(row,2)).second)throw std::runtime_error("duplicate RCC parameter");}
                    if(params.contains("gpio-mask") || params.contains("ahb1-fixed-bits")){
                        if(!params.contains("gpio-mask") || !params.contains("ahb1-fixed-bits"))throw std::runtime_error("incomplete fixed RCC profile");
                        m_fixedGpioMask=params.at("gpio-mask");m_fixedAhbBits=params.at("ahb1-fixed-bits");
                        uint32_t described=0;for(const auto& port:m_ports)described|=1u<<port.index;
                        LqStRcc probe{};if(described!=m_fixedGpioMask || !lq_st_rcc_init_devices(&probe,16000000,m_fixedGpioMask,m_fixedAhbBits))throw std::runtime_error("invalid fixed RCC profile");
                    }
                }
                if(m_dynamic){
                    std::map<std::string,uint32_t> params;
                    for(uint32_t j=0;j<lq_chip_count(&view,LQ_CHIP_PARAMETER);++j){const auto* a=lq_chip_record(&view,LQ_CHIP_PARAMETER,j);
                        if(lq_chip_word(a,0)==i && !params.emplace(lq_chip_string(&view,lq_chip_word(a,1)),lq_chip_word(a,2)).second)throw std::runtime_error("duplicate RCC clock parameter");}
                    if((params.size()!=3 && params.size()!=10 && params.size()!=11) || !params.contains("hsi-start-ns") || !params.contains("hse-start-ns") || !params.contains("pll-lock-ns"))throw std::runtime_error("missing RCC readiness parameters");
                    uint32_t hse=0;for(uint32_t j=0;j<lq_chip_count(&view,LQ_CHIP_CLOCK);++j){const auto* c=lq_chip_record(&view,LQ_CHIP_CLOCK,j);
                        if(std::string_view(lq_chip_string(&view,lq_chip_word(c,0)))=="HSE")hse=lq_chip_word(c,2);}
                    m_clockConfig={16000000,hse,params.at("hsi-start-ns"),params.at("hse-start-ns"),params.at("pll-lock-ns"),0,0,0,0,0,0,0};
                    if(params.size()>=10){
                        for(const auto* key:{"sysclk-max-hz","hclk-max-hz","pclk1-max-hz","pclk2-max-hz","pll-n-min","gpio-mask","ahb1-fixed-bits"})if(!params.contains(key))throw std::runtime_error("incomplete RCC limits");
                        m_clockConfig.sysclk_max_hz=params.at("sysclk-max-hz");m_clockConfig.hclk_max_hz=params.at("hclk-max-hz");
                        m_clockConfig.pclk1_max_hz=params.at("pclk1-max-hz");m_clockConfig.pclk2_max_hz=params.at("pclk2-max-hz");
                        m_clockConfig.pll_n_min=params.at("pll-n-min");m_clockConfig.gpio_mask=params.at("gpio-mask");m_clockConfig.ahb1_fixed_bits=params.at("ahb1-fixed-bits");
                        if(params.size()==11){if(!params.contains("clock-profile"))throw std::runtime_error("missing RCC clock profile");m_clockConfig.profile=params.at("clock-profile");}
                        if(!m_clockConfig.sysclk_max_hz)throw std::runtime_error("empty explicit RCC limits");
                    }
                    LqStRccClock check{};if(!lq_st_rcc_clock_init(&check,m_clockConfig))throw std::runtime_error("invalid RCC nominal clock parameters");
                    unsigned count=0;for(uint32_t j=0;j<lq_chip_count(&view,LQ_CHIP_IRQ);++j){const auto* a=lq_chip_record(&view,LQ_CHIP_IRQ,j);if(lq_chip_word(a,0)!=i)continue;
                        if(std::string_view(lq_chip_string(&view,lq_chip_word(a,2)))!="ready" || lq_chip_word(a,1)>=cpu.external_irqs)throw std::runtime_error("invalid RCC ready IRQ");
                        m_clockIrq=lq_chip_word(a,1);++count;}
                    if(count!=1)throw std::runtime_error("missing/duplicate RCC ready IRQ");
                }
            }
            if(!m_rcc.size)throw std::runtime_error("descriptor needs RCC");
            m_regions.push_back({m_rcc.base,uint64_t(m_rcc.base)+m_rcc.size-1,ModuleKind::Reset,0});
        }
        for(uint32_t i=0;i<lq_chip_count(&view,LQ_CHIP_PERIPHERAL);++i){const auto* r=lq_chip_record(&view,LQ_CHIP_PERIPHERAL,i);
            const std::string_view ip=lq_chip_string(&view,lq_chip_word(r,1));if(ip!="st-flash-clock" && ip!="st-pwr-clock")continue;
            const std::string_view version=lq_chip_string(&view,lq_chip_word(r,2));const bool f411=version=="f411";
            if(!m_dynamic || (version!="f401" && !f411))throw std::runtime_error("FLASH/PWR requires supported checked RCC profile");
            if(f411!=(m_clockConfig.profile==LQ_ST_RCC_PROFILE_F411))throw std::runtime_error("FLASH/PWR and RCC profiles differ");
            if(!m_controlVersion.empty() && m_controlVersion!=version)throw std::runtime_error("FLASH/PWR profile versions differ");m_controlVersion=version;
            const bool power=ip=="st-pwr-clock";auto& b=power?m_power:m_flash;
            if(b.size)throw std::runtime_error("duplicate FLASH/PWR clock control");
            b={lq_chip_word(r,3),lq_chip_word(r,4)};
            if(b.base%4 || b.size<4 || uint64_t(b.base)+b.size>uint64_t(UINT32_MAX)+1)throw std::runtime_error("invalid FLASH/PWR range");
            for(const auto& region:m_regions)if(b.base<=region.end && region.start<uint64_t(b.base)+b.size)throw std::runtime_error("FLASH/PWR register overlap");
            std::map<std::string,uint32_t> p;for(uint32_t j=0;j<lq_chip_count(&view,LQ_CHIP_PARAMETER);++j){const auto* a=lq_chip_record(&view,LQ_CHIP_PARAMETER,j);if(lq_chip_word(a,0)==i && !p.emplace(lq_chip_string(&view,lq_chip_word(a,1)),lq_chip_word(a,2)).second)throw std::runtime_error("duplicate FLASH/PWR parameter");}
            const auto* bus=lq_chip_record(&view,LQ_CHIP_CLOCK,lq_chip_word(r,5));
            if(!bus || std::string_view(lq_chip_string(&view,lq_chip_word(bus,0)))!=(power?"APB1":"AHB"))throw std::runtime_error("invalid FLASH/PWR clock bus");
            if(power){if(p.size()!=(f411?4u:3u) || !p.contains("rcc-apb1-bit") || p.at("rcc-apb1-bit")!=28 || !p.contains("scale2-max-hz") || !p.contains("scale3-max-hz") || (f411 && !p.contains("scale1-max-hz")))throw std::runtime_error("invalid PWR clock parameters");
                m_controlConfig.scale2_hz=p.at("scale2-max-hz");m_controlConfig.scale3_hz=p.at("scale3-max-hz");if(f411){m_controlConfig.scale1_hz=p.at("scale1-max-hz");if(!m_controlConfig.scale1_hz)throw std::runtime_error("missing F411 scale 1 limit");}}
            else{if(p.size()!=2 || !p.contains("vdd-mv") || p.at("vdd-mv")!=3300 || !p.contains("flash-step-hz"))throw std::runtime_error("invalid FLASH clock parameters");m_controlConfig.flash_step_hz=p.at("flash-step-hz");}
            m_regions.push_back({b.base,uint64_t(b.base)+b.size-1,power?ModuleKind::Power:ModuleKind::Flash,0});
        }
        if(m_flash.size || m_power.size){LqStClockControl check{};
            if(!m_flash.size || !m_power.size || !lq_st_clock_control_init(&check,m_controlConfig))throw std::runtime_error("incomplete FLASH/PWR clock profile");m_controls=true;}
        for(uint32_t i=0;i<lq_chip_count(&view,LQ_CHIP_PERIPHERAL);++i){const auto* r=lq_chip_record(&view,LQ_CHIP_PERIPHERAL,i);
            if(std::string_view(lq_chip_string(&view,lq_chip_word(r,1)))!="arm-bitband-rcc-cr")continue;
            if(!m_dynamic || m_rccAlias.size || m_rcc.base<0x40000000 || m_rcc.base>0x400ffffc || std::string_view(lq_chip_string(&view,lq_chip_word(r,2)))!="v1")throw std::runtime_error("unsupported RCC bit-band profile");
            m_rccAlias={lq_chip_word(r,3),lq_chip_word(r,4)};
            if(m_rccAlias.size!=128 || m_rccAlias.base!=0x42000000+(m_rcc.base-0x40000000)*32)throw std::runtime_error("invalid RCC bit-band address");
            unsigned found=0;for(uint32_t j=0;j<lq_chip_count(&view,LQ_CHIP_PARAMETER);++j){const auto* p=lq_chip_record(&view,LQ_CHIP_PARAMETER,j);if(lq_chip_word(p,0)!=i)continue;
                if(std::string_view(lq_chip_string(&view,lq_chip_word(p,1)))!="target" || lq_chip_word(p,2)!=m_rcc.base)throw std::runtime_error("invalid RCC bit-band target");++found;}
            if(found!=1)throw std::runtime_error("missing RCC bit-band target");
            const auto* bus=lq_chip_record(&view,LQ_CHIP_CLOCK,lq_chip_word(r,5));if(!bus || std::string_view(lq_chip_string(&view,lq_chip_word(bus,0)))!="AHB")throw std::runtime_error("invalid RCC bit-band bus");
            m_regions.push_back({m_rccAlias.base,uint64_t(m_rccAlias.base)+m_rccAlias.size-1,ModuleKind::Reset,1});
        }
        if(m_withExti){
            uint32_t owner=LQ_CHIP_NONE;unsigned found=0;
            for(uint32_t i=0;i<lq_chip_count(&view,LQ_CHIP_PERIPHERAL);++i){const auto* r=lq_chip_record(&view,LQ_CHIP_PERIPHERAL,i);
                const std::string_view ip=lq_chip_string(&view,lq_chip_word(r,1)),version=lq_chip_string(&view,lq_chip_word(r,2));
                if(ip!="st-exti" && ip!="st-syscfg")continue;
                const bool route=ip=="st-syscfg";
                if(version!=(route?"f4":"v1"))throw std::runtime_error("unsupported SYSCFG/EXTI version");
                auto& b=route?m_syscfg:m_exti;if(b.size)throw std::runtime_error("duplicate SYSCFG/EXTI IP");
                b={lq_chip_word(r,3),lq_chip_word(r,4)};if(b.base%4 || b.size<24)throw std::runtime_error("invalid SYSCFG/EXTI range");
                m_regions.push_back({b.base,uint64_t(b.base)+b.size-1,ModuleKind::IoMux,route?0u:1u});if(!route)owner=i;++found;
            }
            if(found!=2)throw std::runtime_error("descriptor needs SYSCFG and EXTI");
            const std::array<std::string_view,7> names={"line0","line1","line2","line3","line4","lines5-9","lines10-15"};
            std::set<uint32_t> lines;std::array<bool,7> seen{};LqChipCpuConfig cpu{};
            if(!lq_chip_cpu_config(descriptor.data(),descriptor.size(),&cpu))throw std::runtime_error("invalid EXTI CPU topology");
            for(uint32_t i=0;i<lq_chip_count(&view,LQ_CHIP_IRQ);++i){const auto* r=lq_chip_record(&view,LQ_CHIP_IRQ,i);if(lq_chip_word(r,0)!=owner)continue;
                // IRQ records are {peripheral index, external line, name}.
                const std::string_view name=lq_chip_string(&view,lq_chip_word(r,2));size_t group=0;while(group<names.size() && names[group]!=name)++group;
                const uint32_t line=lq_chip_word(r,1);
                if(group==7 || seen[group] || line>=cpu.external_irqs || !lines.insert(line).second)throw std::runtime_error("invalid EXTI IRQ mapping");
                seen[group]=true;m_irqs[group]=line;
            }
            for(bool present:seen)if(!present)throw std::runtime_error("missing EXTI IRQ group");
            if(m_dynamic && lines.contains(m_clockIrq))throw std::runtime_error("RCC ready IRQ overlaps EXTI");
        }
        if(timers){
            LqChipCpuConfig cpu{};if(!lq_chip_cpu_config(descriptor.data(),descriptor.size(),&cpu))throw std::runtime_error("invalid timer CPU topology");
            std::set<uint32_t> indices,irqs(m_irqs.begin(),m_irqs.end());irqs.insert(m_clockIrq);
            for(uint32_t i=0;i<lq_chip_count(&view,LQ_CHIP_PERIPHERAL);++i){const auto* row=lq_chip_record(&view,LQ_CHIP_PERIPHERAL,i);
                if(std::string_view(lq_chip_string(&view,lq_chip_word(row,1)))!="st-timer")continue;
                std::map<std::string,uint32_t> params;
                for(uint32_t j=0;j<lq_chip_count(&view,LQ_CHIP_PARAMETER);++j){const auto* p=lq_chip_record(&view,LQ_CHIP_PARAMETER,j);
                    if(lq_chip_word(p,0)==i && !params.emplace(lq_chip_string(&view,lq_chip_word(p,1)),lq_chip_word(p,2)).second)throw std::runtime_error("duplicate timer parameter");}
                // Full chip descriptors also list unimplemented timer IPs.
                // This explicit profile opts selected counter blocks in.
                if(!params.contains("checked-counter"))continue;
                if(params.at("checked-counter")!=1 || std::string_view(lq_chip_string(&view,lq_chip_word(row,2)))!="v1")throw std::runtime_error("unsupported timer IP/profile version");
                const auto* clock=lq_chip_record(&view,LQ_CHIP_CLOCK,lq_chip_word(row,5));
                if(!clock || std::string_view(lq_chip_string(&view,lq_chip_word(clock,0)))!="APB1")throw std::runtime_error("timer requires APB1 kernel clock");
                if(params.size()<4 || !params.contains("counter-bits") || !params.contains("timer-index") || !params.contains("rcc-apb1-bit"))throw std::runtime_error("missing timer parameters");
                TimerConfig c{lq_chip_word(row,3),lq_chip_word(row,4),params.at("timer-index"),params.at("counter-bits"),params.at("rcc-apb1-bit"),0,i};
                if(c.base%4 || c.size<0x54 || uint64_t(c.base)+c.size>uint64_t(UINT32_MAX)+1 || (c.bits!=16 && c.bits!=32) || c.gate>3 || c.index<2 || c.index>5 || !indices.insert(c.index).second || (m_timerMask&(1u<<c.gate)))throw std::runtime_error("invalid timer counter/range/gate");
                for(const auto& region:m_regions)if(c.base<=region.end && region.start<uint64_t(c.base)+c.size)throw std::runtime_error("timer register range overlaps another module");
                unsigned count=0;for(uint32_t j=0;j<lq_chip_count(&view,LQ_CHIP_IRQ);++j){const auto* irq=lq_chip_record(&view,LQ_CHIP_IRQ,j);if(lq_chip_word(irq,0)!=i)continue;
                    if(std::string_view(lq_chip_string(&view,lq_chip_word(irq,2)))!="update" || lq_chip_word(irq,1)>=cpu.external_irqs || !irqs.insert(lq_chip_word(irq,1)).second)throw std::runtime_error("invalid/overlapping timer IRQ");
                    c.irq=lq_chip_word(irq,1);++count;}
                if(count!=1)throw std::runtime_error("missing timer update IRQ");
                for(const auto& [name,value]:params){
                    if(name=="checked-counter" || name=="counter-bits" || name=="timer-index" || name=="rcc-apb1-bit")continue;
                    if(name.size()!=16 || name.substr(0,3)!="itr" || name[3]<'0' || name[3]>'3' || name.substr(4)!="-timer-index")throw std::runtime_error("unknown timer parameter");
                    m_linkTargets.push_back({value,c.index,static_cast<uint32_t>(name[3]-'0')});
                }
                m_timerMask|=1u<<c.gate;m_timers.push_back(c);m_regions.push_back({c.base,uint64_t(c.base)+c.size-1,ModuleKind::Timer,c.index});
            }
            if(m_timers.empty())throw std::runtime_error("descriptor has no supported timers");
            for(const auto& r:m_linkTargets){size_t source=0,target=0;
                while(source<m_timers.size() && m_timers[source].index!=r[0])++source;
                while(target<m_timers.size() && m_timers[target].index!=r[1])++target;
                if(source==m_timers.size() || target==m_timers.size() || source==target)throw std::runtime_error("invalid/unselected ITR timer source");
                m_timerLinks.push_back({static_cast<uint8_t>(source),static_cast<uint8_t>(target),static_cast<uint8_t>(r[2])});
            }
        }
        if(usarts){
            LqChipCpuConfig cpu{};if(!m_dynamic || !m_withAf || !m_withCapture || !lq_chip_cpu_config(descriptor.data(),descriptor.size(),&cpu))throw std::runtime_error("USART requires checked clocks/AF/accepted inputs");
            std::set<uint32_t> indices,irqs(m_irqs.begin(),m_irqs.end());irqs.insert(m_clockIrq);for(const auto& t:m_timers)irqs.insert(t.irq);
            for(uint32_t i=0;i<lq_chip_count(&view,LQ_CHIP_PERIPHERAL);++i){const auto* row=lq_chip_record(&view,LQ_CHIP_PERIPHERAL,i);
                if(std::string_view(lq_chip_string(&view,lq_chip_word(row,1)))!="st-usart")continue;
                std::map<std::string,uint32_t> params;
                for(uint32_t j=0;j<lq_chip_count(&view,LQ_CHIP_PARAMETER);++j){const auto* p=lq_chip_record(&view,LQ_CHIP_PARAMETER,j);if(lq_chip_word(p,0)==i && !params.emplace(lq_chip_string(&view,lq_chip_word(p,1)),lq_chip_word(p,2)).second)throw std::runtime_error("duplicate USART parameter");}
                if(!params.contains("checked-async"))continue;
                const auto* bus=lq_chip_record(&view,LQ_CHIP_CLOCK,lq_chip_word(row,5));
                if(params.size()!=3 || params.at("checked-async")!=1 || !params.contains("usart-index") || !params.contains("rcc-apb1-bit") || std::string_view(lq_chip_string(&view,lq_chip_word(row,2)))!="v1" || !bus || std::string_view(lq_chip_string(&view,lq_chip_word(bus,0)))!="APB1")throw std::runtime_error("unsupported USART profile/IP/clock");
                UsartConfig c{lq_chip_word(row,3),lq_chip_word(row,4),params.at("usart-index"),params.at("rcc-apb1-bit"),0,i};
                if(c.base%4 || c.size<28 || uint64_t(c.base)+c.size>uint64_t(UINT32_MAX)+1 || c.index<2 || c.index>3 || !indices.insert(c.index).second || c.gate<17 || c.gate>18 || (m_usartMask&(1u<<c.gate)))throw std::runtime_error("invalid USART index/range/gate");
                for(const auto& region:m_regions)if(c.base<=region.end && region.start<uint64_t(c.base)+c.size)throw std::runtime_error("USART register overlap");
                unsigned found=0;for(uint32_t j=0;j<lq_chip_count(&view,LQ_CHIP_IRQ);++j){const auto* irq=lq_chip_record(&view,LQ_CHIP_IRQ,j);if(lq_chip_word(irq,0)!=i)continue;
                    if(std::string_view(lq_chip_string(&view,lq_chip_word(irq,2)))!="event" || lq_chip_word(irq,1)>=cpu.external_irqs || !irqs.insert(lq_chip_word(irq,1)).second)throw std::runtime_error("invalid USART IRQ");c.irq=lq_chip_word(irq,1);++found;}
                if(found!=1)throw std::runtime_error("missing/duplicate USART IRQ");
                m_usartMask|=1u<<c.gate;m_usarts.push_back(c);m_regions.push_back({c.base,uint64_t(c.base)+c.size-1,ModuleKind::Usart,c.index});
            }
            if(m_usarts.empty())throw std::runtime_error("descriptor has no checked USART");
        }
        if(dma){
            LqChipCpuConfig cpu{};if(!m_dynamic || !lq_chip_cpu_config(descriptor.data(),descriptor.size(),&cpu))throw std::runtime_error("DMA requires checked clock/CPU topology");
            std::set<uint32_t> irqs(m_irqs.begin(),m_irqs.end());irqs.insert(m_clockIrq);for(const auto& t:m_timers)irqs.insert(t.irq);for(const auto& u:m_usarts)irqs.insert(u.irq);
            for(uint32_t i=0;i<lq_chip_count(&view,LQ_CHIP_PERIPHERAL);++i){const auto* row=lq_chip_record(&view,LQ_CHIP_PERIPHERAL,i);
                if(std::string_view(lq_chip_string(&view,lq_chip_word(row,1)))!="st-dma")continue;
                std::map<std::string,uint32_t> p;for(uint32_t j=0;j<lq_chip_count(&view,LQ_CHIP_PARAMETER);++j){const auto* a=lq_chip_record(&view,LQ_CHIP_PARAMETER,j);if(lq_chip_word(a,0)==i && !p.emplace(lq_chip_string(&view,lq_chip_word(a,1)),lq_chip_word(a,2)).second)throw std::runtime_error("duplicate DMA parameter");}
                if(!p.contains("checked-m2m") && !p.contains("checked-peripheral"))continue;
                for(const auto* key:{"dma-index","rcc-ahb1-bit","dma-sram-base","dma-sram-size","dma-flash-base","dma-flash-size"})if(!p.contains(key))throw std::runtime_error("missing DMA parameter");
                const auto* clock=lq_chip_record(&view,LQ_CHIP_CLOCK,lq_chip_word(row,5));
                const bool peripheral=p.contains("checked-peripheral");
                if(p.size()!=7 || p.at(peripheral?"checked-peripheral":"checked-m2m")!=1 || p.at("dma-index")<1 || p.at("dma-index")>2 || (!peripheral && p.at("dma-index")!=2) || p.at("rcc-ahb1-bit")!=20+p.at("dma-index") || !clock || std::string_view(lq_chip_string(&view,lq_chip_word(clock,0)))!="AHB" || std::string_view(lq_chip_string(&view,lq_chip_word(row,2)))!="f4")throw std::runtime_error("unsupported DMA IP/profile/clock");
                DmaConfig c{lq_chip_word(row,3),lq_chip_word(row,4),p.at("dma-index"),p.at("rcc-ahb1-bit"),p.at("dma-sram-base"),p.at("dma-sram-size"),p.at("dma-flash-base"),p.at("dma-flash-size")};
                c.owner=i;c.peripheral=peripheral;
                if(c.base%4 || c.size<0xd0 || uint64_t(c.base)+c.size>uint64_t(UINT32_MAX)+1 || (m_dmaMask&(1u<<c.gate)))throw std::runtime_error("invalid/duplicate DMA register range");
                for(const auto& region:m_regions)if(c.base<=region.end && region.start<uint64_t(c.base)+c.size)throw std::runtime_error("DMA register overlap");
                // Restrict the first F405 integration to the documented bus-matrix
                // SRAM/flash windows. In particular CCM and MMIO are excluded.
                if(c.sramBase!=0x20000000 || c.sramSize>0x20000 || !c.sramSize || c.flashBase!=0x08000000 || c.flashSize>0x100000 || !c.flashSize)throw std::runtime_error("unsupported F405 DMA reachability window");
                bool ram=false,flash=false;for(uint32_t j=0;j<lq_chip_count(&view,LQ_CHIP_MEMORY);++j){const auto* r=lq_chip_record(&view,LQ_CHIP_MEMORY,j);
                    if(lq_chip_word(r,1)==c.sramBase && lq_chip_word(r,2)==c.sramSize && (lq_chip_word(r,3)&3)==3 && lq_chip_word(r,4)==1)ram=true;
                    if(lq_chip_word(r,1)==c.flashBase && lq_chip_word(r,2)==c.flashSize && (lq_chip_word(r,3)&1) && lq_chip_word(r,4)==3)flash=true;
                }if(!ram || !flash)throw std::runtime_error("DMA windows disagree with chip storage");
                std::array<bool,8> seen{};for(uint32_t j=0;j<lq_chip_count(&view,LQ_CHIP_IRQ);++j){const auto* r=lq_chip_record(&view,LQ_CHIP_IRQ,j);if(lq_chip_word(r,0)!=i)continue;const std::string name=lq_chip_string(&view,lq_chip_word(r,2));
                    if(name.size()!=7 || name.substr(0,6)!="stream" || name[6]<'0' || name[6]>'7')throw std::runtime_error("invalid DMA IRQ name");const unsigned s=name[6]-'0',irq=lq_chip_word(r,1);
                    if(seen[s] || irq>=cpu.external_irqs || !irqs.insert(irq).second)throw std::runtime_error("invalid/overlapping DMA IRQ");seen[s]=true;c.irqs[s]=irq;
                }for(bool present:seen)if(!present)throw std::runtime_error("missing DMA stream IRQ");
                m_dmaMask|=1u<<c.gate;m_dmas.push_back(c);m_regions.push_back({c.base,uint64_t(c.base)+c.size-1,ModuleKind::Dma,c.index});
            }if(m_dmas.empty())throw std::runtime_error("descriptor has no checked DMA");
            std::set<std::array<size_t,3>> used;
            for(uint32_t i=0;i<lq_chip_count(&view,LQ_CHIP_DMA);++i){const auto* row=lq_chip_record(&view,LQ_CHIP_DMA,i);size_t d=0,u=0;
                while(d<m_dmas.size() && m_dmas[d].owner!=lq_chip_word(row,2))++d;
                while(u<m_usarts.size() && m_usarts[u].owner!=lq_chip_word(row,0))++u;
                if(d==m_dmas.size() || u==m_usarts.size() || !m_dmas[d].peripheral)continue;
                const std::string_view name=lq_chip_string(&view,lq_chip_word(row,1));const unsigned stream=lq_chip_word(row,3),channel=lq_chip_word(row,4);
                if((name!="rx" && name!="tx") || stream>7 || channel>7 || !used.insert({d,stream,channel}).second)throw std::runtime_error("invalid/ambiguous USART DMA route");
                m_dmaRoutes.push_back({d,u,stream,channel,name=="tx"});
            }
            for(size_t i=0;i<m_dmas.size();++i)if(m_dmas[i].peripheral){bool found=false;for(const auto& r:m_dmaRoutes)if(r.dma==i)found=true;if(!found)throw std::runtime_error("selected DMA controller has no peripheral routes");}
        }
        std::set<std::string> pins;
        for(uint32_t i=0;i<lq_chip_count(&view,LQ_CHIP_PIN);++i){const auto* r=lq_chip_record(&view,LQ_CHIP_PIN,i);
            if(lq_chip_word(r,1)!=LQ_CHIP_NONE)continue;const std::string name=lq_chip_string(&view,lq_chip_word(r,0));
            if(name=="NRST")continue;
            if(name.size()<3 || name.size()>4 || name[0]!='P' || name[1]<'A' || name[1]>'I')throw std::runtime_error("unsupported STM32 pad name");
            unsigned bit=0;for(size_t j=2;j<name.size();++j){if(name[j]<'0' || name[j]>'9')throw std::runtime_error("invalid STM32 pad number");bit=bit*10+name[j]-'0';}
            const unsigned port=name[1]-'A';if(bit>15 || !ports.contains(port) || !pins.insert(name).second || name!="P"+std::string(1,name[1])+std::to_string(bit))throw std::runtime_error("invalid or duplicate STM32 pad");
            m_pins.push_back({name,ModuleKind::Gpio,port,bit});
        }
        if(m_pins.empty())throw std::runtime_error("descriptor has no GPIO package pins");
        if(m_withAf){
            std::set<uint32_t> used;std::set<std::array<uint32_t,4>> inputRoutes;
            for(uint32_t i=0;i<lq_chip_count(&view,LQ_CHIP_PIN);++i){const auto* row=lq_chip_record(&view,LQ_CHIP_PIN,i);const uint32_t owner=lq_chip_word(row,2);
                size_t timer=0;while(timer<m_timers.size() && m_timers[timer].owner!=owner)++timer;if(timer==m_timers.size())continue;
                const std::string_view signal=lq_chip_string(&view,lq_chip_word(row,3));
                const bool etr=signal=="etr";
                if(!etr && (signal.size()!=3 || signal.substr(0,2)!="ch" || signal[2]<'1' || signal[2]>'4'))continue;
                const std::string_view name=lq_chip_string(&view,lq_chip_word(row,0));const PinMapping* pin=nullptr;
                for(const auto& candidate:m_pins)if(candidate.pinId==name){pin=&candidate;break;}
                const uint32_t function=lq_chip_word(row,1);
                if(!pin || function>15)throw std::runtime_error("invalid timer AF pin/function");
                const uint32_t key=pin->moduleIndex*256+pin->bitOrLine*16+function;
                if(!etr && !used.insert(key).second)throw std::runtime_error("ambiguous timer AF producer");
                if(etr && !inputRoutes.insert({pin->moduleIndex,pin->bitOrLine,function,static_cast<uint32_t>(timer)}).second)throw std::runtime_error("duplicate timer ETR route");
                m_afRoutes.push_back({pin->moduleIndex,pin->bitOrLine,function,static_cast<uint32_t>(timer),etr?4u:static_cast<uint32_t>(signal[2]-'1')});
            }
            for(uint32_t i=0;i<lq_chip_count(&view,LQ_CHIP_PIN);++i){const auto* row=lq_chip_record(&view,LQ_CHIP_PIN,i);size_t slot=0;
                while(slot<m_usarts.size() && m_usarts[slot].owner!=lq_chip_word(row,2))++slot;if(slot==m_usarts.size())continue;
                const std::string_view signal=lq_chip_string(&view,lq_chip_word(row,3));if(signal!="tx" && signal!="rx")continue;
                const std::string_view name=lq_chip_string(&view,lq_chip_word(row,0));const PinMapping* pin=nullptr;for(const auto& p:m_pins)if(p.pinId==name){pin=&p;break;}
                const uint32_t af=lq_chip_word(row,1);if(!pin || af>15 || !used.insert(pin->moduleIndex*256+pin->bitOrLine*16+af).second)throw std::runtime_error("invalid/duplicate USART AF route");
                m_usartRoutes.push_back({pin->moduleIndex,pin->bitOrLine,af,static_cast<uint32_t>(slot),signal=="tx"});
            }
            for(size_t slot=0;slot<m_usarts.size();++slot)for(bool tx:{false,true}){bool found=false;for(const auto& r:m_usartRoutes)if(r.slot==slot && r.tx==tx)found=true;if(!found)throw std::runtime_error("USART needs TX/RX package routes");}
            if(m_afRoutes.empty())throw std::runtime_error("descriptor has no timer AF routes");
        }
    }
    const char* chipId() const override {return m_name.c_str();}
    QemuLaunchSpec buildLaunchArgs(std::string_view) const override {throw std::runtime_error("checked GPIO profile requires in-process LQEMU");}
    std::span<const MemoryRegion> memoryRegions() const override {return m_regions;}
    std::span<const PinMapping> pinMap() const override {return m_pins;}
    std::vector<std::unique_ptr<QemuModule>> createModules() const override {
        if(auto active=m_signals.lock();active && active->access.bound()){
            active->access.beforeMutation();throw std::logic_error("checked peripheral modules are bound to a runtime");
        }
        if(m_withExti && !m_signals.expired())throw std::runtime_error("EXTI adapter already has live modules");
        std::shared_ptr<Signals> signals;
        if(m_dynamic){auto clock=std::make_shared<ClockSignals>(m_clockConfig,m_timerMask|m_usartMask|(m_controls?(1u<<28):0),m_dmaMask);
            for(const auto& c:m_timers)clock->timers.push_back(TimerState{&clock->link.timer[clock->timers.size()],c,false});
            clock->link.count=static_cast<unsigned>(m_timers.size());clock->links=m_timerLinks;
            clock->candidateTimers.resize(m_timers.size());clock->withAf=m_withAf;clock->routes=m_afRoutes;
            for(const auto& c:m_usarts)clock->usarts.push_back(UsartState{{},c,false});clock->candidateUsarts.resize(m_usarts.size());clock->usartRoutes=m_usartRoutes;
            for(const auto& c:m_dmas)clock->dmas.push_back(DmaState{{},c,{}});clock->candidateDmas.resize(m_dmas.size());
            clock->dmaRoutes=m_dmaRoutes;
            clock->withControls=m_controls;if(m_controls && !lq_st_clock_control_init(&clock->controls,m_controlConfig))throw std::logic_error("FLASH/PWR initialization failed");
            m_clockSignals=clock;signals=std::move(clock);}
        else signals=std::make_shared<Signals>();m_signals=signals;
        signals->withRcc=m_withRcc;if(m_withRcc){if(m_dynamic)signals->rcc=m_clockSignals.lock()->clock.gates;else if(!lq_st_rcc_init_devices(&signals->rcc,16000000,m_fixedGpioMask,m_fixedAhbBits))throw std::logic_error("RCC initialization failed");}
        std::vector<std::unique_ptr<QemuModule>> out;for(const auto& p:m_ports)out.push_back(std::make_unique<Module>(p,signals));
        if(m_withExti){out.push_back(std::make_unique<ExtiModule>(m_syscfg,true,signals));out.push_back(std::make_unique<ExtiModule>(m_exti,false,signals));}
        if(m_dynamic)out.push_back(std::make_unique<ClockModule>(m_rcc,m_clockSignals.lock()));
        else if(m_withRcc)out.push_back(std::make_unique<RccModule>(m_rcc,signals,m_fixedGpioMask,m_fixedAhbBits));
        for(size_t i=0;i<m_timers.size();++i)out.push_back(std::make_unique<TimerModule>(m_timers[i],m_clockSignals.lock(),i));
        for(size_t i=0;i<m_usarts.size();++i)out.push_back(std::make_unique<UsartModule>(m_usarts[i],m_clockSignals.lock(),i));
        for(size_t i=0;i<m_dmas.size();++i)out.push_back(std::make_unique<DmaModule>(m_dmas[i],m_clockSignals.lock(),i));
        if(m_rccAlias.size)out.push_back(std::make_unique<RccBitBandModule>(m_rccAlias,m_rcc,m_clockSignals.lock()));
        if(m_controls){out.push_back(std::make_unique<ClockControlModule>(m_flash,m_clockSignals.lock(),false));out.push_back(std::make_unique<ClockControlModule>(m_power,m_clockSignals.lock(),true));}
        if(auto clock=m_clockSignals.lock();clock && clock->linked())clock->initLink(clock->clock.now);return out;
    }
    std::vector<CheckedIrq> sampleCheckedIrqs(uint64_t) override {
        std::vector<CheckedIrq> changes;const auto signals=m_signals.lock();if(!m_withExti || !signals)return changes;
        if(signals->inputsDirty || signals->irqDirty)signals->access.beforeMutation();
        if(signals->inputsDirty){for(const auto& port:m_ports){uint32_t pads=0;lq_st_gpio_read(&signals->gpio[port.index],16,4,&pads);lq_st_exti_sample(&signals->exti,port.index,static_cast<uint16_t>(pads));}signals->inputsDirty=false;signals->irqDirty=true;}
        if(!signals->irqDirty)return changes;signals->irqDirty=false;
        const uint16_t active=lq_st_exti_irq(&signals->exti);const std::array<uint16_t,7> masks={1,2,4,8,16,0x3e0,0xfc00};
        for(size_t i=0;i<masks.size();++i){const bool level=(active&masks[i])!=0;if(level!=signals->published[i]){changes.push_back({m_irqs[i],level});signals->published[i]=level;}}
        if(auto clock=m_clockSignals.lock()){const bool level=lq_st_rcc_clock_irq(&clock->clock);if(level!=clock->irqPublished){changes.push_back({m_clockIrq,level});clock->irqPublished=level;}
            for(auto& timer:clock->timers){const bool active=lq_st_timer_irq(&timer.model());if(active!=timer.published){changes.push_back({timer.config.irq,active});timer.published=active;}}
            for(auto& u:clock->usarts){const bool active=lq_st_usart_irq(&u.model);if(active!=u.published){changes.push_back({u.config.irq,active});u.published=active;}}
            for(auto& d:clock->dmas)for(unsigned i=0;i<8;++i){const bool active=lq_st_dma_irq(&d.model,i);if(active!=d.published[i]){changes.push_back({d.config.irqs[i],active});d.published[i]=active;}}}
        return changes;
    }
    bool requiresCheckedClock() const override {return m_dynamic;}
    void startClock(uint64_t origin) override {
        if(auto s=m_clockSignals.lock()){
            s->access.beforeMutation();
            s->clock.now=origin;
            for(auto& d:s->dmas)if(!lq_st_dma_init(&d.model,d.config.index,origin,16000000,1))throw std::runtime_error("DMA origin invalid");
            for(auto& u:s->usarts)if(!lq_st_usart_init(&u.model,origin,16000000,1))throw std::runtime_error("USART origin invalid");
            if(s->linked()){s->initLink(origin);return;}
            for(auto& t:s->timers)if(!lq_st_timer_init(&t.model(),t.config.bits,origin,16000000,1))throw std::runtime_error("timer origin invalid");
        }
    }
    bool clockBoundaryPending() const override {
        const auto s=m_clockSignals.lock();return s && !s->stopped && (s->planned || lq_st_rcc_clock_pending(&s->clock));
    }
    std::optional<Request> prepareClock(uint64_t at) override {
        auto s=m_clockSignals.lock();if(!s || s->stopped)return {};
        if(s->prepared)throw std::logic_error("RCC clock transaction already prepared");
        if(s->dmas.empty() && !s->planned && !lq_st_rcc_clock_pending(&s->clock))return {};
        s->access.beforeMutation();
        s->advanceDma(at);
        if(!s->planned){
            if(!lq_st_rcc_clock_pending(&s->clock))return {};
            if(!lq_st_rcc_clock_switch(&s->clock,&s->candidate))throw std::runtime_error("RCC ready source exceeds bus limits");
            s->effects={};s->planned=true;
        }
        LqStRccRates before{},after{};
        if(!lq_st_rcc_clock_rates(&s->clock,&before) || !lq_st_rcc_clock_rates(&s->candidate,&after))throw std::logic_error("RCC clock plan invalid");
        if(s->withControls){s->candidateControls=s->controls;
            if(!lq_st_clock_control_clock(&s->candidateControls,after.hclk.num,after.hclk.den,(s->candidate.apb1enr&(1u<<28))!=0,(s->candidate.apb1rstr&(1u<<28))!=0,(s->candidate.cr&(1u<<24))!=0)){s->planned=false;throw std::runtime_error("FLASH latency/VOS excludes RCC clock plan");}}
        if(after.hclk.den!=1){s->planned=false;throw std::runtime_error("RCC fractional Hz not supported by native clock capability");}
        if(s->token==UINT64_MAX)throw std::overflow_error("RCC clock transaction token exhausted");
        if(s->linked()){
            s->advanceLink(at);s->candidateLink=s->link;uint32_t gates=0,resets=0;
            for(size_t i=0;i<s->timers.size();++i){if(s->candidate.apb1enr&(1u<<s->timers[i].config.gate))gates|=1u<<i;if(s->candidate.apb1rstr&(1u<<s->timers[i].config.gate))resets|=1u<<i;}
            if(!lq_st_timer_link_clock(&s->candidateLink,at,after.apb1_timer.num,after.apb1_timer.den,gates,resets))throw std::runtime_error("timer link clock plan rejected");
        }else for(size_t i=0;i<s->timers.size();++i){const auto& t=s->timers[i];auto& candidate=s->candidateTimers[i];candidate=t.model();
            if(!lq_st_timer_clock(&candidate,at,after.apb1_timer.num,after.apb1_timer.den,(s->candidate.apb1enr&(1u<<t.config.gate))!=0,(s->candidate.apb1rstr&(1u<<t.config.gate))!=0))throw std::overflow_error("timer clock plan exceeds numeric domain");}
        for(size_t i=0;i<s->usarts.size();++i){const auto& u=s->usarts[i];auto& candidate=s->candidateUsarts[i];candidate=u.model;
            if(!lq_st_usart_clock(&candidate,at,after.pclk1.num,after.pclk1.den,(s->candidate.apb1enr&(1u<<u.config.gate))!=0,(s->candidate.apb1rstr&(1u<<u.config.gate))!=0))throw std::overflow_error("USART clock plan rejected");}
        for(size_t i=0;i<s->dmas.size();++i){const auto& d=s->dmas[i];auto& candidate=s->candidateDmas[i];candidate=d.model;
            if(!lq_st_dma_clock(&candidate,at,after.hclk.num,after.hclk.den,(s->candidate.gates.ahb1enr&(1u<<d.config.gate))!=0,(s->candidate.gates.ahb1rstr&(1u<<d.config.gate))!=0))throw std::overflow_error("DMA clock plan rejected");}
        s->prepared=true;return Request{++s->token,after.hclk.num,before.hclk.num!=after.hclk.num || before.hclk.den!=after.hclk.den};
    }
    void finishClock(uint64_t token,bool success) override {
        auto s=m_clockSignals.lock();if(!s || !s->prepared || token!=s->token)throw std::logic_error("invalid RCC clock transaction completion");
        s->access.beforeMutation();
        if(success){
            s->clock=s->candidate;s->rcc=s->clock.gates;if(s->withControls)s->controls=s->candidateControls;
            if(s->linked())s->link=s->candidateLink;else for(size_t i=0;i<s->timers.size();++i)s->timers[i].model()=s->candidateTimers[i];
            for(size_t i=0;i<s->usarts.size();++i)s->usarts[i].model=s->candidateUsarts[i];
            for(size_t i=0;i<s->dmas.size();++i)s->dmas[i].model=s->candidateDmas[i];
            s->syncDmaRequests();
            for(unsigned i=0;i<9;++i)if((s->effects.gpio_reset>>i)&1)lq_st_gpio_reset(&s->gpio[i]);
            if(s->effects.syscfg_reset)lq_st_exti_route_reset(&s->exti);
            s->refreshAf();
            s->inputsDirty=true;s->irqDirty=s->captureDirty=true;
        }
        s->prepared=s->planned=false;
    }
    void stopClock() override {if(auto s=m_clockSignals.lock()){s->access.beforeMutation();s->stopped=true;s->planned=s->prepared=false;}}
    void bindMemory(std::span<const CheckedMemoryRegion> regions) {if(auto s=m_clockSignals.lock();s && !s->dmas.empty()){s->access.beforeMutation();s->memory.bind(regions);}}
    std::vector<CheckedMemoryRange> takeMemoryWrites() {if(auto s=m_clockSignals.lock();s && !s->dmas.empty())return s->memory.takeWrites();return {};}
    bool memoryInputReady() const {
        auto s=m_clockSignals.lock();return s && s->access.live() && s->memory.inputWindowReady();
    }
    void releaseMemory() noexcept {if(auto s=m_clockSignals.lock()){
        try{s->access.beforeMutation();}catch(...){return;} // keep live leases on a refused release
        s->memory.release();
    }}
    void setMemoryAccessGuard(CheckedMemorySource::AccessGuard guard) {
        if(auto s=m_clockSignals.lock())s->memory.setAccessGuard(std::move(guard));
        else throw std::logic_error("checked DMA memory guard has no models");
    }
    bool usesAcceptedInputs() const override {return m_withCapture;}
    std::optional<uint64_t> acceptedInputsStableUntil(uint64_t at) const override {
        // The peripheral guard revokes the AcceptedInputs producer before a
        // GPIO or peripheral mutation. Reuse the same bounded horizon that
        // certifies those models; no solver-input promise survives a mutation.
        if(!m_withCapture)return {};
        return checkedPeripheralDeadline(at);
    }
    bool bindCheckedPeripheralAccess(simulation::AcceptedAccessView view,Invalidate invalidate) override {
        auto s=m_signals.lock();return s && s->access.bind(std::move(view),std::move(invalidate));
    }
    void releaseCheckedPeripheralAccess() override {if(auto s=m_signals.lock())s->access.release();}
    std::optional<uint64_t> checkedPeripheralDeadline(uint64_t at) const override {
        const auto s=m_clockSignals.lock();
        if(!s || !s->access.live() || s->stopped || s->planned || s->prepared ||
           s->inputsDirty || s->irqDirty || (m_withCapture && s->captureDirty) ||
           s->clock.now>at || lq_st_rcc_clock_pending(&s->clock))return {};
        uint64_t next=lq_st_rcc_clock_next(&s->clock),due=UINT64_MAX;
        if(s->linked()){
            if(s->link.now>at || !lq_st_timer_link_deadline(&s->link,&due))return {};
            next=std::min(next,due);
        }else for(const auto& timer:s->timers){
            if(timer.model().clock.now_ns>at || !lq_st_timer_deadline(&timer.model(),&due))return {};
            next=std::min(next,due);
        }
        for(const auto& u:s->usarts){
            if(u.model.clock.now_ns>at || !lq_st_usart_deadline(&u.model,&due))return {};
            next=std::min(next,due);
        }
        for(const auto& d:s->dmas){
            if(d.model.clock.now_ns>at || !lq_st_dma_deadline(&d.model,&due))return {};
            next=std::min(next,due);
        }
        // Finite preparation horizon, even for idle models. No unbounded
        // native grant or extrapolation of a nominal peripheral clock.
        const uint64_t bound=at>UINT64_MAX-1000000?UINT64_MAX:at+1000000;
        next=std::min(next,bound);
        return next>at?std::optional<uint64_t>(next):std::nullopt;
    }
    bool acceptInputs(uint64_t at) override {
        auto s=m_clockSignals.lock();if(!m_withCapture || !s || s->stopped || !s->captureDirty)return false;
        if(s->planned || s->prepared)throw std::logic_error("accepted inputs during RCC transaction");
        s->access.beforeMutation();
        if(!s->dmaRoutes.empty())s->advanceDma(at);
        std::array<uint8_t,LQ_ST_TIMER_LINK_MAX> inputValid{},inputLevels{};
        for(size_t i=0;i<s->timers.size();++i){
            const auto& current=s->timers[i].model();uint8_t valid=0,levels=0,needed=lq_st_timer_uses_etr(&current)?16:0;
            for(unsigned c=0;c<4;++c){const unsigned selection=(current.ccmr[c/2]>>(8*(c%2)))&3;if(selection==1 || selection==2)needed|=static_cast<uint8_t>(1u<<(selection==2?(c^1):c));}
            for(const auto& route:s->routes){
                if(route.timer!=i || !(needed&(1u<<route.channel)))continue;
                const auto& gpio=s->gpio[route.port];
                if(((gpio.moder>>(2*route.pin))&3)!=2 || ((gpio.afr[route.pin/8]>>(4*(route.pin%8)))&15)!=route.af)continue;
                if(valid&(1u<<route.channel))throw std::runtime_error("ambiguous timer TI input pads");
                valid|=static_cast<uint8_t>(1u<<route.channel);if(gpio.pads&(1u<<route.pin))levels|=static_cast<uint8_t>(1u<<route.channel);
            }
            inputValid[i]=valid;inputLevels[i]=levels;
            if(s->linked())continue;
            auto& candidate=s->candidateTimers[i];candidate=current;
            if(!lq_st_timer_inputs(&candidate,valid,levels,at))throw std::overflow_error("timer accepted input domain exceeded");
        }
        for(size_t i=0;i<s->usarts.size();++i){bool valid=false,high=true;
            for(const auto& r:s->usartRoutes){if(r.tx || r.slot!=i)continue;const auto& g=s->gpio[r.port];
                if(((g.moder>>(2*r.pin))&3)!=2 || ((g.afr[r.pin/8]>>(4*(r.pin%8)))&15)!=r.af)continue;
                if(valid)throw std::runtime_error("ambiguous USART RX pads");valid=true;high=(g.pads&(1u<<r.pin))!=0;
            }
            auto& candidate=s->candidateUsarts[i];candidate=s->usarts[i].model;
            if(!lq_st_usart_input(&candidate,valid,high,at))throw std::overflow_error("USART accepted input rejected");
        }
        if(s->linked()){
            if(!lq_st_timer_link_inputs(&s->link,inputValid.data(),inputLevels.data(),at))throw std::runtime_error("timer link input snapshot rejected");
        }else for(size_t i=0;i<s->timers.size();++i)s->timers[i].model()=s->candidateTimers[i];
        for(size_t i=0;i<s->usarts.size();++i)s->usarts[i].model=s->candidateUsarts[i];
        s->syncDmaRequests();
        s->captureDirty=false;s->irqDirty=true;s->refreshAf();return true;
    }
};
// Only DMA profiles advertise memory access. Other profiles keep the previous
// CPU pump path, with no extra memory-drain mutex on every instruction.
class DmaAdapter final:public Adapter,public CheckedMemorySource,public CheckedFirmwareProfile {
    std::vector<uint8_t> m_descriptor;
public:
    explicit DmaAdapter(std::span<const uint8_t> d):Adapter(d,true,true,true,true,true,true,true,true),m_descriptor(d.begin(),d.end()){}
    bool acceptsCheckedDescriptor(std::span<const uint8_t> d) const override {
        return d.size()==m_descriptor.size() && std::equal(d.begin(),d.end(),m_descriptor.begin());
    }
    void bindCheckedMemory(std::span<const CheckedMemoryRegion> regions) override {bindMemory(regions);}
    bool setCheckedMemoryAccessGuard(AccessGuard guard) override {setMemoryAccessGuard(std::move(guard));return true;}
    bool checkedMemoryInputReady() const override {return memoryInputReady();}
    std::vector<CheckedMemoryRange> takeCheckedMemoryWrites() override {return takeMemoryWrites();}
    void releaseCheckedMemory() noexcept override {releaseMemory();}
};
}
std::unique_ptr<IMcuAdapter> makeCheckedStm32GpioAdapter(std::span<const uint8_t> descriptor){return std::make_unique<Adapter>(descriptor);}
std::unique_ptr<IMcuAdapter> makeCheckedStm32ExtiAdapter(std::span<const uint8_t> descriptor){return std::make_unique<Adapter>(descriptor,true);}
std::unique_ptr<IMcuAdapter> makeCheckedStm32RccAdapter(std::span<const uint8_t> descriptor){return std::make_unique<Adapter>(descriptor,true,true);}
std::unique_ptr<IMcuAdapter> makeCheckedStm32ClockAdapter(std::span<const uint8_t> descriptor){return std::make_unique<Adapter>(descriptor,true,true,true);}
std::unique_ptr<IMcuAdapter> makeCheckedStm32TimerAdapter(std::span<const uint8_t> descriptor){return std::make_unique<Adapter>(descriptor,true,true,true,true);}
std::unique_ptr<IMcuAdapter> makeCheckedStm32PwmAdapter(std::span<const uint8_t> descriptor){return std::make_unique<Adapter>(descriptor,true,true,true,true,true);}
std::unique_ptr<IMcuAdapter> makeCheckedStm32CaptureAdapter(std::span<const uint8_t> descriptor){return std::make_unique<Adapter>(descriptor,true,true,true,true,true,true);}
std::unique_ptr<IMcuAdapter> makeCheckedStm32UsartAdapter(std::span<const uint8_t> descriptor){return std::make_unique<Adapter>(descriptor,true,true,true,true,true,true,true);}
std::unique_ptr<IMcuAdapter> makeCheckedStm32DmaAdapter(std::span<const uint8_t> descriptor){return std::make_unique<DmaAdapter>(descriptor);}
}
