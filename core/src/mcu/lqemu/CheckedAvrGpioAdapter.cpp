// SPDX-License-Identifier: GPL-3.0-or-later
#include "CheckedAvrGpioAdapter.hpp"
#include "CheckedAcceptedInputs.hpp"
#include "CheckedFirmwareProfile.hpp"
#include "CheckedSubwordModule.hpp"
#include "CheckedTimedModule.hpp"
#include "CheckedEpochSource.hpp"
#include "CheckedIrqSource.hpp"
#include "CheckedIrqAcceptance.hpp"
#include "lqemu/chip_cpu.h"
#include "lasecsimul/MonitorByteQueue.hpp"
extern "C" {
#include "gpio.h"
#include "timer0.h"
#include "timer1.h"
#include "timer2.h"
#include "timer4.h"
#include "adc.h"
#include "usart.h"
#include "usb.h"
}
#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <stdexcept>
#include <string>
namespace lasecsimul::mcu::lqemu {
namespace {
constexpr uint32_t dataTag=0x800000;
constexpr double supply=5.0,outputOhms=40.0,pullupOhms=30000.0,threshold=2.5;
struct Signals {
    LqAvrGpio gpio{};
    LqAvrTimer0 timer{};
    LqAvrTimer1 timer1{};
    LqAvrTimer1 timer3{};
    LqAvrTimer2 timer2{};
    LqAvrTimer4 timer4{};
    LqAvrAdc adc{};
    LqAvrUsart usart{};
    LqAvrUsb usb{};
    std::array<MonitorByteQueue,2> usartMonitor;
    std::string model;
    uint64_t origin=0;bool timerActive=false;
    std::array<uint8_t,5> pads{},pending{};
    std::array<std::array<double,8>,5> voltage{};
    std::array<std::array<double,8>,5> acceptedVoltage{};
    std::array<std::array<uint64_t,8>,5> stamped{};
    uint64_t accepted=0;bool observed=false;
    explicit Signals(const std::string& name):model(name){if(lq_avr_gpio_init(&gpio,model.c_str()) || lq_avr_timer0_init(&timer,model.c_str()) || lq_avr_timer1_init(&timer1,model.c_str()) || lq_avr_adc_init(&adc,model.c_str()) || lq_avr_usart_init(&usart,model.c_str()) || (model=="atmega32u4"?(lq_avr_timer3_init(&timer3,model.c_str()) || lq_avr_timer4_init(&timer4,model.c_str()) || lq_avr_usb_init(&usb,model.c_str())):lq_avr_timer2_init(&timer2,model.c_str())))throw std::runtime_error("invalid AVR GPIO/peripheral model");}
    unsigned rxBit() const {return model=="atmega32u4"?2:0;}
    unsigned txBit() const {return rxBit()+1;}
    std::array<uint32_t,14> analogInputs(const std::array<std::array<double,8>,5>& volts) const {
        std::array<uint32_t,14> uv{};
        auto sample=[&](unsigned port,unsigned bit){return uint32_t(std::llround(std::clamp(volts[port][bit],0.0,supply)*1000000));};
        if(model=="atmega328p")for(unsigned ch=0;ch<6;++ch)uv[ch]=sample(1,ch);
        else {
            for(unsigned ch:{0u,1u,4u,5u,6u,7u})uv[ch]=sample(4,ch);
            uv[8]=sample(2,4);uv[9]=sample(2,6);uv[10]=sample(2,7);
            for(unsigned ch=11;ch<14;++ch)uv[ch]=sample(0,ch-7);
        }
        return uv;
    }
    void reserveUsart(const LqAvrUsart& next){
        const auto sent=next.tx_sequence-usart.tx_sequence,received=next.rx_sequence-usart.rx_sequence;
        if(sent>2 || received>1)throw std::logic_error("AVR USART monitor sequence mismatch");
        usartMonitor[1].reserve(size_t(sent));usartMonitor[0].reserve(size_t(received));
    }
    void commitUsart(const LqAvrUsart& next){
        reserveUsart(next);const auto first=usart.tx_sequence,received=next.rx_sequence-usart.rx_sequence;usart=next;
        for(auto i=first;i<next.tx_sequence;++i)usartMonitor[1].push(uint8_t(next.tx_completed[i&1]));
        if(received)usartMonitor[0].push(uint8_t(next.rx_word));
    }
    uint64_t cycleAt(uint64_t ns) const {
        if(!timerActive || ns<origin)throw std::runtime_error("AVR Timer0 requires an active monotonic execution epoch");
        const auto elapsed=ns-origin;
        // floor(elapsed * 16 MHz): quotient first, preserving the half-ns phase.
        return (elapsed/125)*2+((elapsed%125)*2)/125;
    }
    uint64_t halfAt(uint64_t ns) const {
        if(!timerActive || ns<origin)throw std::runtime_error("AVR Timer4 requires an active monotonic epoch");
        const auto elapsed=ns-origin;return (elapsed/125)*4+((elapsed%125)*4)/125;
    }
    uint64_t timeAtHalf(uint64_t half) const {
        const auto whole=half/4;if(whole>UINT64_MAX/125)return UINT64_MAX;
        const auto ns=whole*125,fraction=((half%4)*125+3)/4;
        return fraction>UINT64_MAX-ns || ns+fraction>UINT64_MAX-origin?UINT64_MAX:origin+ns+fraction;
    }
    uint64_t timeAt(uint64_t cycle) const {
        const auto whole=cycle/2;
        if(whole>UINT64_MAX/125)return UINT64_MAX;
        const auto ns=whole*125;
        const uint64_t fraction=(cycle&1)?63:0;
        if(fraction>UINT64_MAX-ns || ns+fraction>UINT64_MAX-origin)return UINT64_MAX;
        return origin+ns+fraction;
    }
    void advanceTimers(uint64_t ns){
        auto a=timer;auto b=timer1;auto c=timer3;auto d=timer2;auto e=timer4;const auto at=cycleAt(ns);
        if(lq_avr_timer0_advance(&a,at) || lq_avr_timer1_advance(&b,at) || (model=="atmega32u4"?lq_avr_timer1_advance(&c,at):lq_avr_timer2_advance(&d,at)))throw std::runtime_error("AVR timer time moved backwards");
        if(model=="atmega32u4" && lq_avr_timer4_advance(&e,halfAt(ns)))throw std::runtime_error("AVR Timer4 time moved backwards");
        timer=a;timer1=b;timer3=c;timer2=d;timer4=e;
    }
};
class Module final:public QemuModule,public CheckedSubwordModule,public CheckedTimedModule {
    std::shared_ptr<Signals> m_signals;unsigned m_port;
    bool valid(uint32_t bit) const {return bit<8 && (m_signals->gpio.mask[m_port]&(1u<<bit));}
    void address(uint64_t at,unsigned size) const {
        if(size!=1 || !owns(at))throw std::runtime_error("AVR GPIO requires a mapped byte register");
    }
public:
    Module(std::shared_ptr<Signals> signals,unsigned port):QemuModule(ModuleKind::Gpio,port,dataTag+0x23+3*port,dataTag+0x25+3*port),m_signals(std::move(signals)),m_port(port){}
    void reset() override {
        auto& s=*m_signals;s.gpio.ddr[m_port]=s.gpio.port[m_port]=s.gpio.external_mask[m_port]=s.gpio.external_level[m_port]=0;
        s.pads[m_port]=s.pending[m_port]=0;s.voltage[m_port]={};s.acceptedVoltage[m_port]={};s.stamped[m_port]={};s.observed=false;s.accepted=0;
        // The shared register model only compares these stamps for ordering;
        // this instance consistently uses Core nanoseconds, not CPU cycles.
        s.gpio.observed=false;s.gpio.last_cycle=0;
    }
    bool supportsCheckedWidth(uint64_t at,unsigned size,bool) const override {return owns(at) && size==1;}
    uint32_t readCheckedWidth(uint64_t at,unsigned size,uint64_t ns) override {
        address(at,size);uint8_t value=0;auto& s=*m_signals;
        if(lq_avr_gpio_read(&s.gpio,uint16_t(at-dataTag),ns,&value))throw std::runtime_error("invalid AVR GPIO read time/register");
        // Physical pad feedback, including outputs and loaded pullups, is the
        // last accepted solve. The isolated digital model's latch readback is
        // intentionally not used for PIN in this electrical adapter.
        uint8_t disabled=m_port==1 && s.model=="atmega328p"?s.adc.didr:0;
        if(s.model=="atmega32u4")disabled=m_port==4?s.adc.didr:m_port==0?uint8_t((s.adc.didr2&0x38)<<1):m_port==2?uint8_t(((s.adc.didr2&1)<<4)|((s.adc.didr2&6)<<5)):0;
        return at==memStart()?s.pads[m_port]&s.gpio.mask[m_port]&~disabled:value;
    }
    void writeCheckedWidth(uint64_t at,uint32_t value,unsigned size,uint64_t ns) override {
        address(at,size);
        if(value>255 || lq_avr_gpio_write(&m_signals->gpio,uint16_t(at-dataTag),uint8_t(value),ns))throw std::runtime_error("invalid AVR GPIO write time/register");
    }
    uint64_t readCheckedAt(uint64_t at,uint64_t ns) override {return readCheckedWidth(at,1,ns);}
    uint64_t readRegister(uint64_t) override {throw std::runtime_error("AVR GPIO read requires an accepted timestamp");}
    void writeRegister(uint64_t,uint64_t) override {throw std::runtime_error("AVR GPIO write requires an accepted timestamp");}
    void writeRegisterAt(uint64_t at,uint64_t value,uint64_t ns) override {
        if(value>255)throw std::runtime_error("AVR GPIO value exceeds byte");writeCheckedWidth(at,uint32_t(value),1,ns);
    }
    bool isOutputEnabled(uint32_t bit) const override {
        if(!valid(bit))return false;
        if(m_port==2){
            if(bit==m_signals->txBit() && m_signals->usart.tx_enabled)return true;
            if(bit==m_signals->rxBit() && (m_signals->usart.b&16))return false;
        }
        return (m_signals->gpio.ddr[m_port]&(1u<<bit))!=0;
    }
    bool outputLevel(uint32_t bit) const override {
        if(!valid(bit))return false;
        if(m_port==2 && bit==m_signals->txBit() && m_signals->usart.tx_enabled)return lq_avr_usart_tx_level(&m_signals->usart);
        return (m_signals->gpio.port[m_port]&(1u<<bit))!=0;
    }
    PullState pullState(uint32_t bit) const override {return valid(bit) && !isOutputEnabled(bit) && outputLevel(bit)?PullState::Up:PullState::None;}
    bool pinAnalog(uint32_t bit,double& volts,double& ohms) const override {
        if(!valid(bit))return false;
        if(isOutputEnabled(bit)){volts=outputLevel(bit)?supply:0;ohms=outputOhms;return true;}
        if(pullState(bit)==PullState::Up){volts=supply;ohms=pullupOhms;return true;}
        return false;
    }
    void pinStates(std::span<const uint32_t> bits,std::span<uint8_t> out) const override {
        for(size_t i=0;i<bits.size() && i<out.size();++i){double v=0,r=0;const auto bit=bits[i];uint8_t state=0;
            if(isOutputEnabled(bit))state=uint8_t(kPinOutputEnabled|(outputLevel(bit)?kPinOutputHigh:0));
            else if(pullState(bit)==PullState::Up)state=kPinPullUp;
            if(pinAnalog(bit,v,r))state|=kPinAnalog;out[i]=state;
        }
    }
    void setInputVoltageAt(uint32_t bit,double voltage,uint64_t ns) override {
        if(!valid(bit) || !std::isfinite(voltage))throw std::runtime_error("invalid AVR pad voltage/bit");
        auto& s=*m_signals;s.voltage[m_port][bit]=voltage;s.stamped[m_port][bit]=ns;s.pending[m_port]|=uint8_t(1u<<bit);
    }
    void setInputLevelAt(uint32_t bit,bool high,uint64_t ns) override {setInputVoltageAt(bit,high?supply:0,ns);}
    void setInputLevel(uint32_t bit,bool high) override {setInputLevelAt(bit,high,m_signals->accepted);}
};
class UsartModule final:public QemuModule,public CheckedSubwordModule,public CheckedTimedModule {
    std::shared_ptr<Signals> state;
    void address(uint64_t at,unsigned size) const {if(size!=1 || !owns(at))throw std::runtime_error("AVR USART requires a mapped byte register");}
public:
    explicit UsartModule(std::shared_ptr<Signals> s):QemuModule(ModuleKind::Usart,s->model=="atmega32u4"?1:0,dataTag+(s->model=="atmega32u4"?0xc8:0xc0),dataTag+(s->model=="atmega32u4"?0xce:0xc6)),state(std::move(s)){}
    void reset() override {if(lq_avr_usart_init(&state->usart,state->model.c_str()))throw std::runtime_error("AVR USART reset failed");for(auto& q:state->usartMonitor)q.clear();}
    bool supportsCheckedWidth(uint64_t at,unsigned size,bool) const override {return owns(at) && size==1;}
    uint32_t readCheckedWidth(uint64_t at,unsigned size,uint64_t ns) override {
        address(at,size);auto next=state->usart;uint8_t value=0;
        if(lq_avr_usart_read(&next,uint16_t(at-dataTag),state->cycleAt(ns),&value))throw std::runtime_error("unsupported AVR USART read/time");state->commitUsart(next);return value;
    }
    void writeCheckedWidth(uint64_t at,uint32_t value,unsigned size,uint64_t ns) override {
        address(at,size);auto next=state->usart;
        if(value>255 || lq_avr_usart_write(&next,uint16_t(at-dataTag),uint8_t(value),state->cycleAt(ns)))throw std::runtime_error("unsupported AVR USART mode/write/time");state->commitUsart(next);
    }
    uint64_t readCheckedAt(uint64_t at,uint64_t ns) override {return readCheckedWidth(at,1,ns);}
    uint64_t readRegister(uint64_t at) override {if(at==memStart()+LSDN_USART_CORE_RX_BUSY)return state->usart.rx_stage!=0;throw std::runtime_error("AVR USART read requires accepted time");}
    void writeRegister(uint64_t,uint64_t) override {throw std::runtime_error("AVR USART write requires accepted time");}
    void writeRegisterAt(uint64_t at,uint64_t value,uint64_t ns) override {if(value>255)throw std::runtime_error("AVR USART exceeds byte");writeCheckedWidth(at,uint32_t(value),1,ns);}
    bool drainMonitorByte(bool tx,uint8_t& out) override {return state->usartMonitor[tx?1:0].pop(out);}
    void beginMonitorDrain(bool tx) override {state->usartMonitor[tx?1:0].beginDrain();}
    void endMonitorDrain(bool tx,bool commit) override {auto& q=state->usartMonitor[tx?1:0];if(commit)q.commitDrain();else q.rollbackDrain();}
    size_t injectRxBytes(const uint8_t*,size_t) override {throw std::runtime_error("AVR USART receive injection unavailable; connect an electrical source");}
    uint64_t nextWakeupDelayNs(uint64_t now) const override {
        if(!state->timerActive)return kNoWakeup;uint64_t due=UINT64_MAX;
        if(lq_avr_usart_deadline(&state->usart,&due))throw std::runtime_error("AVR USART deadline failed");
        const auto ns=due==UINT64_MAX?UINT64_MAX:state->timeAt(due);return ns==UINT64_MAX?kNoWakeup:ns>now?ns-now:0;
    }
    void onWakeup(uint64_t ns) override {
        if(!state->timerActive)return;auto next=state->usart;
        if(lq_avr_usart_advance(&next,state->cycleAt(ns)))throw std::runtime_error("AVR USART wakeup failed");state->commitUsart(next);
    }
};
class UsbModule final:public QemuModule,public CheckedSubwordModule,public CheckedTimedModule {
    std::shared_ptr<Signals> state;
    void address(uint64_t at,unsigned size) const {if(size!=1 || !owns(at))throw std::runtime_error("AVR USB requires a mapped byte register");}
public:
    UsbModule(std::shared_ptr<Signals> s,unsigned instance,unsigned first,unsigned last)
        :QemuModule(ModuleKind::Power,instance,dataTag+first,dataTag+last),state(std::move(s)){}
    uint64_t readCheckedAt(uint64_t at,uint64_t ns) override {return readCheckedWidth(at,1,ns);}
    uint64_t readRegister(uint64_t) override {throw std::runtime_error("AVR USB read requires accepted time");}
    void writeRegister(uint64_t,uint64_t) override {throw std::runtime_error("AVR USB write requires accepted time");}
    void writeRegisterAt(uint64_t at,uint64_t value,uint64_t ns) override {if(value>255)throw std::runtime_error("AVR USB exceeds byte");writeCheckedWidth(at,uint32_t(value),1,ns);}
    void reset() override {if(!index() && lq_avr_usb_init(&state->usb,state->model.c_str()))throw std::runtime_error("AVR USB reset failed");}
    bool supportsCheckedWidth(uint64_t at,unsigned size,bool) const override {return owns(at) && size==1;}
    uint32_t readCheckedWidth(uint64_t at,unsigned size,uint64_t ns) override {
        address(at,size);auto next=state->usb;uint8_t value=0;
        if(lq_avr_usb_read(&next,uint16_t(at-dataTag),state->cycleAt(ns),&value))throw std::runtime_error("unsupported AVR USB register/read");
        state->usb=next;return value;
    }
    void writeCheckedWidth(uint64_t at,uint32_t value,unsigned size,uint64_t ns) override {
        address(at,size);if(value>255)throw std::runtime_error("AVR USB byte value overflow");auto next=state->usb;
        if(lq_avr_usb_write(&next,uint16_t(at-dataTag),uint8_t(value),state->cycleAt(ns)))throw std::runtime_error("unsupported AVR USB register/write");
        state->usb=next;
    }
    uint64_t nextWakeupDelayNs(uint64_t now) const override {
        if(index() || !state->timerActive)return kNoWakeup;uint64_t due=UINT64_MAX;
        if(lq_avr_usb_deadline(&state->usb,&due))throw std::runtime_error("AVR USB PLL deadline failed");
        const auto ns=due==UINT64_MAX?UINT64_MAX:state->timeAt(due);return ns==UINT64_MAX?kNoWakeup:ns>now?ns-now:0;
    }
    void onWakeup(uint64_t ns) override {
        if(!index() && state->timerActive && lq_avr_usb_advance(&state->usb,state->cycleAt(ns)))throw std::runtime_error("AVR USB PLL wakeup failed");
    }
};
class AdcModule final:public QemuModule,public CheckedSubwordModule,public CheckedTimedModule {
    std::shared_ptr<Signals> state;
    void address(uint64_t at,unsigned size) const {if(size!=1 || !owns(at))throw std::runtime_error("AVR ADC requires a mapped byte register");}
public:
    explicit AdcModule(std::shared_ptr<Signals> s):QemuModule(ModuleKind::Adc,0,dataTag+0x78,dataTag+0x7e),state(std::move(s)){}
    void reset() override {if(lq_avr_adc_init(&state->adc,state->model.c_str()))throw std::runtime_error("AVR ADC reset failed");}
    bool supportsCheckedWidth(uint64_t at,unsigned size,bool) const override {return owns(at) && size==1;}
    uint32_t readCheckedWidth(uint64_t at,unsigned size,uint64_t ns) override {
        address(at,size);uint8_t value=0;
        if(lq_avr_adc_read(&state->adc,uint16_t(at-dataTag),state->cycleAt(ns),&value))throw std::runtime_error("unsupported AVR ADC read/time");return value;
    }
    void writeCheckedWidth(uint64_t at,uint32_t value,unsigned size,uint64_t ns) override {
        address(at,size);if(value>255 || lq_avr_adc_write(&state->adc,uint16_t(at-dataTag),uint8_t(value),state->cycleAt(ns)))throw std::runtime_error("unsupported AVR ADC mode/reference/channel/write/time");
    }
    uint64_t readCheckedAt(uint64_t at,uint64_t ns) override {return readCheckedWidth(at,1,ns);}
    uint64_t readRegister(uint64_t) override {throw std::runtime_error("AVR ADC read requires accepted time");}
    void writeRegister(uint64_t,uint64_t) override {throw std::runtime_error("AVR ADC write requires accepted time");}
    void writeRegisterAt(uint64_t at,uint64_t value,uint64_t ns) override {if(value>255)throw std::runtime_error("AVR ADC exceeds byte");writeCheckedWidth(at,uint32_t(value),1,ns);}
    uint64_t nextWakeupDelayNs(uint64_t now) const override {
        if(!state->timerActive)return kNoWakeup;uint64_t due=UINT64_MAX;
        if(lq_avr_adc_deadline(&state->adc,&due))throw std::runtime_error("AVR ADC deadline failed");
        const auto ns=due==UINT64_MAX?UINT64_MAX:state->timeAt(due);return ns==UINT64_MAX?kNoWakeup:ns>now?ns-now:0;
    }
    void onWakeup(uint64_t ns) override {if(state->timerActive && lq_avr_adc_advance(&state->adc,state->cycleAt(ns)))throw std::runtime_error("AVR ADC wakeup failed");}
};
class TimerModule final:public QemuModule,public CheckedSubwordModule,public CheckedTimedModule {
    std::shared_ptr<Signals> m_signals;
    void address(uint64_t at,unsigned size) const {
        if(size!=1 || !owns(at))throw std::runtime_error("AVR Timer0 requires a mapped byte register");
    }
public:
    TimerModule(std::shared_ptr<Signals> signals,unsigned index,uint32_t first,uint32_t last)
        :QemuModule(ModuleKind::Timer,index,dataTag+first,dataTag+last),m_signals(std::move(signals)){}
    void reset() override {
        if(index())return;auto& s=*m_signals;
        if(lq_avr_timer0_init(&s.timer,s.model.c_str()))throw std::runtime_error("AVR Timer0 reset failed");
        s.timerActive=false;s.origin=0;
    }
    bool supportsCheckedWidth(uint64_t at,unsigned size,bool) const override {return owns(at) && size==1;}
    uint32_t readCheckedWidth(uint64_t at,unsigned size,uint64_t ns) override {
        address(at,size);uint8_t value=0;auto& s=*m_signals;
        if(at==dataTag+0x43 && s.model=="atmega328p"){
            auto a=s.timer;auto b=s.timer2;uint8_t other=0;const auto cycle=s.cycleAt(ns);
            if(lq_avr_timer0_read(&a,0x43,cycle,&value) || lq_avr_timer2_read(&b,0x43,cycle,&other))throw std::runtime_error("invalid shared AVR GTCCR read");
            s.timer=a;s.timer2=b;return value|other;
        }
        if(lq_avr_timer0_read(&s.timer,uint16_t(at-dataTag),s.cycleAt(ns),&value))throw std::runtime_error("unsupported AVR Timer0 read/time");
        return value;
    }
    void writeCheckedWidth(uint64_t at,uint32_t value,unsigned size,uint64_t ns) override {
        address(at,size);auto& s=*m_signals;
        if(at==dataTag+0x43){
            auto a=s.timer;auto b=s.timer1;auto c=s.timer3;auto d=s.timer2;const auto cycle=s.cycleAt(ns);
            if(value>255 || (value&0x7c) || (s.model=="atmega32u4" && (value&2)) ||
                lq_avr_timer0_write(&a,0x43,uint8_t(value&0x81),cycle) || lq_avr_timer1_write(&b,0x43,uint8_t(value&0x81),cycle) ||
                (s.model=="atmega32u4"?lq_avr_timer1_write(&c,0x43,uint8_t(value&0x81),cycle):lq_avr_timer2_write(&d,0x43,uint8_t(value&0x82),cycle)))
                throw std::runtime_error("unsupported shared AVR GTCCR write");
            s.timer=a;s.timer1=b;s.timer3=c;s.timer2=d;return;
        }
        if(value>255 || lq_avr_timer0_write(&s.timer,uint16_t(at-dataTag),uint8_t(value),s.cycleAt(ns)))
            throw std::runtime_error("unsupported AVR Timer0 mode/source/output/write/time");
    }
    uint64_t readCheckedAt(uint64_t at,uint64_t ns) override {return readCheckedWidth(at,1,ns);}
    uint64_t readRegister(uint64_t) override {throw std::runtime_error("AVR Timer0 read requires an accepted timestamp");}
    void writeRegister(uint64_t,uint64_t) override {throw std::runtime_error("AVR Timer0 write requires an accepted timestamp");}
    void writeRegisterAt(uint64_t at,uint64_t value,uint64_t ns) override {
        if(value>255)throw std::runtime_error("AVR Timer0 value exceeds byte");writeCheckedWidth(at,uint32_t(value),1,ns);
    }
    uint64_t nextWakeupDelayNs(uint64_t now) const override {
        const auto& s=*m_signals;if(index() || !s.timerActive)return kNoWakeup;
        auto timer=s.timer;
        if(lq_avr_timer0_advance(&timer,s.cycleAt(now)))throw std::runtime_error("AVR Timer0 deadline time moved backwards");
        // A pending but not yet published edge must be committed at now.
        if(timer.flags!=s.timer.flags)return 0;
        uint64_t cycle=UINT64_MAX;
        if(lq_avr_timer0_deadline(&timer,&cycle))throw std::runtime_error("AVR Timer0 deadline failed");
        const uint64_t due=cycle==UINT64_MAX?UINT64_MAX:s.timeAt(cycle);
        return due==UINT64_MAX?kNoWakeup:due>now?due-now:0;
    }
    void onWakeup(uint64_t ns) override {if(!index() && m_signals->timerActive)m_signals->advanceTimers(ns);}
};
class TimerTwoModule final:public QemuModule,public CheckedSubwordModule,public CheckedTimedModule {
    std::shared_ptr<Signals> m_signals;
    void address(uint64_t at,unsigned size) const {if(size!=1 || !owns(at))throw std::runtime_error("AVR Timer2 requires a mapped byte register");}
public:
    TimerTwoModule(std::shared_ptr<Signals> s,unsigned index,uint32_t first,uint32_t last):QemuModule(ModuleKind::Timer,index,dataTag+first,dataTag+last),m_signals(std::move(s)){}
    void reset() override {if(index()==6 && lq_avr_timer2_init(&m_signals->timer2,m_signals->model.c_str()))throw std::runtime_error("AVR Timer2 reset failed");}
    bool supportsCheckedWidth(uint64_t at,unsigned size,bool) const override {return owns(at) && size==1;}
    uint32_t readCheckedWidth(uint64_t at,unsigned size,uint64_t ns) override {
        address(at,size);uint8_t value=0;auto& s=*m_signals;
        if(lq_avr_timer2_read(&s.timer2,uint16_t(at-dataTag),s.cycleAt(ns),&value))throw std::runtime_error("unsupported AVR Timer2 read/time");
        return value;
    }
    void writeCheckedWidth(uint64_t at,uint32_t value,unsigned size,uint64_t ns) override {
        address(at,size);auto& s=*m_signals;
        if(value>255 || lq_avr_timer2_write(&s.timer2,uint16_t(at-dataTag),uint8_t(value),s.cycleAt(ns)))throw std::runtime_error("unsupported AVR Timer2 mode/source/output/write/time");
    }
    uint64_t readCheckedAt(uint64_t at,uint64_t ns) override {return readCheckedWidth(at,1,ns);}
    uint64_t readRegister(uint64_t) override {throw std::runtime_error("AVR Timer2 read requires accepted time");}
    void writeRegister(uint64_t,uint64_t) override {throw std::runtime_error("AVR Timer2 write requires accepted time");}
    void writeRegisterAt(uint64_t at,uint64_t value,uint64_t ns) override {if(value>255)throw std::runtime_error("AVR Timer2 value exceeds byte");writeCheckedWidth(at,uint32_t(value),1,ns);}
    uint64_t nextWakeupDelayNs(uint64_t now) const override {
        const auto& s=*m_signals;if(index()!=6 || !s.timerActive)return kNoWakeup;auto timer=s.timer2;
        if(lq_avr_timer2_advance(&timer,s.cycleAt(now)))throw std::runtime_error("AVR Timer2 deadline moved backwards");
        if(timer.flags!=s.timer2.flags)return 0;
        uint64_t cycle=UINT64_MAX;if(lq_avr_timer2_deadline(&timer,&cycle))throw std::runtime_error("AVR Timer2 deadline failed");
        const auto due=cycle==UINT64_MAX?UINT64_MAX:s.timeAt(cycle);return due==UINT64_MAX?kNoWakeup:due>now?due-now:0;
    }
    void onWakeup(uint64_t ns) override {if(index()==6 && m_signals->timerActive)m_signals->advanceTimers(ns);}
};
class TimerFourModule final:public QemuModule,public CheckedSubwordModule,public CheckedTimedModule {
    std::shared_ptr<Signals> state;
    void address(uint64_t at,unsigned size) const {if(size!=1 || !owns(at))throw std::runtime_error("AVR Timer4 requires a mapped byte register");}
public:
    TimerFourModule(std::shared_ptr<Signals> s,unsigned i,uint32_t first,uint32_t last):QemuModule(ModuleKind::Timer,i,dataTag+first,dataTag+last),state(std::move(s)){}
    void reset() override {if(index()==9 && lq_avr_timer4_init(&state->timer4,state->model.c_str()))throw std::runtime_error("AVR Timer4 reset failed");}
    bool supportsCheckedWidth(uint64_t at,unsigned size,bool) const override {return owns(at) && size==1;}
    uint32_t readCheckedWidth(uint64_t at,unsigned size,uint64_t ns) override {
        address(at,size);uint8_t value=0;
        if(lq_avr_timer4_read(&state->timer4,uint16_t(at-dataTag),state->halfAt(ns),&value))throw std::runtime_error("unsupported AVR Timer4 read/time");return value;
    }
    void writeCheckedWidth(uint64_t at,uint32_t value,unsigned size,uint64_t ns) override {
        address(at,size);if(value>255 || lq_avr_timer4_write(&state->timer4,uint16_t(at-dataTag),uint8_t(value),state->halfAt(ns)))throw std::runtime_error("unsupported AVR Timer4 mode/source/output/write/time");
    }
    uint64_t readCheckedAt(uint64_t at,uint64_t ns) override {return readCheckedWidth(at,1,ns);}
    uint64_t readRegister(uint64_t) override {throw std::runtime_error("AVR Timer4 read requires accepted time");}
    void writeRegister(uint64_t,uint64_t) override {throw std::runtime_error("AVR Timer4 write requires accepted time");}
    void writeRegisterAt(uint64_t at,uint64_t value,uint64_t ns) override {if(value>255)throw std::runtime_error("AVR Timer4 exceeds byte");writeCheckedWidth(at,uint32_t(value),1,ns);}
    uint64_t nextWakeupDelayNs(uint64_t now) const override {
        if(index()!=9 || !state->timerActive)return kNoWakeup;auto t=state->timer4;
        if(lq_avr_timer4_advance(&t,state->halfAt(now)))throw std::runtime_error("AVR Timer4 deadline moved backwards");
        if(t.visible.flags!=state->timer4.visible.flags)return 0;
        uint64_t half=UINT64_MAX;if(lq_avr_timer4_deadline(&t,&half))throw std::runtime_error("AVR Timer4 deadline failed");
        const auto due=half==UINT64_MAX?UINT64_MAX:state->timeAtHalf(half);return due==UINT64_MAX?kNoWakeup:due>now?due-now:0;
    }
    void onWakeup(uint64_t ns) override {if(index()==9 && state->timerActive)state->advanceTimers(ns);}
};
class Timer16Module final:public QemuModule,public CheckedSubwordModule,public CheckedTimedModule {
    std::shared_ptr<Signals> m_signals;
    LqAvrTimer1& counter() const {return index()<6?m_signals->timer1:m_signals->timer3;}
    bool mainBlock() const {return index()==3 || index()==6;}
    void address(uint64_t at,unsigned size) const {if(size!=1 || !owns(at))throw std::runtime_error("AVR 16-bit timer requires a mapped byte register");}
public:
    Timer16Module(std::shared_ptr<Signals> s,unsigned index,uint32_t first,uint32_t last):QemuModule(ModuleKind::Timer,index,dataTag+first,dataTag+last),m_signals(std::move(s)){}
    void reset() override {
        if(!mainBlock())return;
        const int status=index()==3?lq_avr_timer1_init(&counter(),m_signals->model.c_str()):lq_avr_timer3_init(&counter(),m_signals->model.c_str());
        if(status)throw std::runtime_error("AVR 16-bit timer reset failed");
    }
    bool supportsCheckedWidth(uint64_t at,unsigned size,bool) const override {return owns(at) && size==1;}
    uint32_t readCheckedWidth(uint64_t at,unsigned size,uint64_t ns) override {
        address(at,size);auto& s=*m_signals;uint8_t value=0;
        if(lq_avr_timer1_read(&counter(),uint16_t(at-dataTag),s.cycleAt(ns),&value))throw std::runtime_error("unsupported AVR 16-bit timer read/time");
        return value;
    }
    void writeCheckedWidth(uint64_t at,uint32_t value,unsigned size,uint64_t ns) override {
        address(at,size);auto& s=*m_signals;
        if(value>255 || lq_avr_timer1_write(&counter(),uint16_t(at-dataTag),uint8_t(value),s.cycleAt(ns)))throw std::runtime_error("unsupported AVR 16-bit timer mode/source/output/write/time");
    }
    uint64_t readCheckedAt(uint64_t at,uint64_t ns) override {return readCheckedWidth(at,1,ns);}
    uint64_t readRegister(uint64_t) override {throw std::runtime_error("AVR 16-bit timer read requires accepted time");}
    void writeRegister(uint64_t,uint64_t) override {throw std::runtime_error("AVR 16-bit timer write requires accepted time");}
    void writeRegisterAt(uint64_t at,uint64_t value,uint64_t ns) override {if(value>255)throw std::runtime_error("AVR 16-bit timer value exceeds byte");writeCheckedWidth(at,uint32_t(value),1,ns);}
    uint64_t nextWakeupDelayNs(uint64_t now) const override {
        const auto& s=*m_signals;if(!mainBlock() || !s.timerActive)return kNoWakeup;auto timer=counter();
        if(lq_avr_timer1_advance(&timer,s.cycleAt(now)))throw std::runtime_error("AVR 16-bit timer deadline moved backwards");
        if(timer.flags!=counter().flags)return 0;
        uint64_t cycle=UINT64_MAX;
        if(lq_avr_timer1_deadline(&timer,&cycle))throw std::runtime_error("AVR 16-bit timer deadline failed");
        const auto due=cycle==UINT64_MAX?UINT64_MAX:s.timeAt(cycle);return due==UINT64_MAX?kNoWakeup:due>now?due-now:0;
    }
    void onWakeup(uint64_t ns) override {if(mainBlock() && m_signals->timerActive)m_signals->advanceTimers(ns);}
};
class Adapter final:public IMcuAdapter,public CheckedAcceptedInputs,public CheckedFirmwareProfile,
                    public CheckedEpochSource,public CheckedIrqSource,public CheckedIrqAcceptance {
    std::vector<uint8_t> m_descriptor;
    std::string m_model,m_name;LqAvrGpio m_shape{};
    std::vector<MemoryRegion> m_regions;std::vector<PinMapping> m_pins;
    mutable std::weak_ptr<Signals> m_signals;
public:
    explicit Adapter(std::span<const uint8_t> descriptor):m_descriptor(descriptor.begin(),descriptor.end()){
        LqChipView view{};LqChipCpuConfig config{};
        if(!lq_chip_open(&view,descriptor.data(),descriptor.size()) || !lq_chip_cpu_config(descriptor.data(),descriptor.size(),&config) ||
           config.format!=3 || std::string(config.architecture)!="avre" || config.reset_hz!=16000000 || config.priority_bits ||
           lq_chip_count(&view,LQ_CHIP_MEMORY)!=2 || lq_chip_count(&view,LQ_CHIP_PERIPHERAL) || lq_chip_count(&view,LQ_CHIP_CLOCK)!=1)
            throw std::runtime_error("unsupported AVR GPIO CPU descriptor");
        m_model=config.model;m_name="checked-"+m_model+"-gpio";
        if(lq_avr_gpio_init(&m_shape,m_model.c_str()) || config.external_irqs!=(m_model=="atmega32u4"?42u:25u))throw std::runtime_error("unsupported AVR GPIO model/topology");
        unsigned flash=0,ram=0;
        for(uint32_t i=0;i<2;++i){const auto* r=lq_chip_record(&view,LQ_CHIP_MEMORY,i);
            const auto base=lq_chip_word(r,1),size=lq_chip_word(r,2),access=lq_chip_word(r,3),kind=lq_chip_word(r,4);
            if(base==0 && size==32768 && access==5 && kind==3)++flash;
            else if(base==0x800100 && size==(m_model=="atmega32u4"?2560u:2048u) && access==3 && kind==1)++ram;
            else throw std::runtime_error("unsupported AVR GPIO storage layout");}
        const auto* clock=lq_chip_record(&view,LQ_CHIP_CLOCK,0);
        if(flash!=1 || ram!=1 || lq_chip_word(clock,1)!=UINT32_MAX || lq_chip_word(clock,2)!=16000000 || lq_chip_word(clock,3)!=1 || lq_chip_word(clock,4)!=1)
            throw std::runtime_error("unsupported AVR GPIO clock/storage");
        for(unsigned p=0;p<m_shape.ports;++p){m_regions.push_back({dataTag+0x23+3*p,dataTag+0x25+3*p,ModuleKind::Gpio,p});
            for(unsigned b=0;b<8;++b)if(m_shape.mask[p]&(1u<<b))m_pins.push_back({std::string("P")+char('B'+p)+std::to_string(b),ModuleKind::Gpio,p,b});}
        m_regions.push_back({dataTag+0x43,dataTag+0x48,ModuleKind::Timer,0});
        m_regions.push_back({dataTag+0x35,dataTag+0x35,ModuleKind::Timer,1});
        m_regions.push_back({dataTag+0x6e,dataTag+0x6e,ModuleKind::Timer,2});
        m_regions.push_back({dataTag+0x80,dataTag+(m_model=="atmega32u4"?0x8d:0x8b),ModuleKind::Timer,3});
        m_regions.push_back({dataTag+0x36,dataTag+0x36,ModuleKind::Timer,4});
        m_regions.push_back({dataTag+0x6f,dataTag+0x6f,ModuleKind::Timer,5});
        if(m_model=="atmega32u4"){
            m_regions.push_back({dataTag+0x90,dataTag+0x9d,ModuleKind::Timer,6});
            m_regions.push_back({dataTag+0x38,dataTag+0x38,ModuleKind::Timer,7});
            m_regions.push_back({dataTag+0x71,dataTag+0x71,ModuleKind::Timer,8});
            m_regions.push_back({dataTag+0xbe,dataTag+0xc4,ModuleKind::Timer,9});
            m_regions.push_back({dataTag+0xcf,dataTag+0xd4,ModuleKind::Timer,10});
            m_regions.push_back({dataTag+0x39,dataTag+0x39,ModuleKind::Timer,11});
            m_regions.push_back({dataTag+0x72,dataTag+0x72,ModuleKind::Timer,12});
            m_regions.push_back({dataTag+0x78,dataTag+0x7e,ModuleKind::Adc,0});
            m_regions.push_back({dataTag+0xc8,dataTag+0xce,ModuleKind::Usart,1});
            m_regions.push_back({dataTag+0x49,dataTag+0x49,ModuleKind::Power,0});
            m_regions.push_back({dataTag+0x52,dataTag+0x52,ModuleKind::Power,1});
            m_regions.push_back({dataTag+0xd7,dataTag+0xda,ModuleKind::Power,2});
            m_regions.push_back({dataTag+0xe0,dataTag+0xe3,ModuleKind::Power,3});
        }else{
            m_regions.push_back({dataTag+0xb0,dataTag+0xb6,ModuleKind::Timer,6});
            m_regions.push_back({dataTag+0x37,dataTag+0x37,ModuleKind::Timer,7});
            m_regions.push_back({dataTag+0x70,dataTag+0x70,ModuleKind::Timer,8});
            m_regions.push_back({dataTag+0x78,dataTag+0x7e,ModuleKind::Adc,0});
            m_regions.push_back({dataTag+0xc0,dataTag+0xc6,ModuleKind::Usart,0});
        }
    }
    const char* chipId() const override {return m_name.c_str();}
    QemuLaunchSpec buildLaunchArgs(std::string_view) const override {throw std::runtime_error("AVR GPIO profile requires checked CPU, not external QEMU");}
    std::span<const MemoryRegion> memoryRegions() const override {return m_regions;}
    std::span<const PinMapping> pinMap() const override {return m_pins;}
    std::vector<std::unique_ptr<QemuModule>> createModules() const override {
        auto state=std::make_shared<Signals>(m_model);std::vector<std::unique_ptr<QemuModule>> modules;
        for(unsigned p=0;p<m_shape.ports;++p)modules.push_back(std::make_unique<Module>(state,p));
        modules.push_back(std::make_unique<TimerModule>(state,0,0x43,0x48));
        modules.push_back(std::make_unique<TimerModule>(state,1,0x35,0x35));
        modules.push_back(std::make_unique<TimerModule>(state,2,0x6e,0x6e));
        modules.push_back(std::make_unique<Timer16Module>(state,3,0x80,m_model=="atmega32u4"?0x8d:0x8b));
        modules.push_back(std::make_unique<Timer16Module>(state,4,0x36,0x36));
        modules.push_back(std::make_unique<Timer16Module>(state,5,0x6f,0x6f));
        if(m_model=="atmega32u4"){
            modules.push_back(std::make_unique<Timer16Module>(state,6,0x90,0x9d));
            modules.push_back(std::make_unique<Timer16Module>(state,7,0x38,0x38));
            modules.push_back(std::make_unique<Timer16Module>(state,8,0x71,0x71));
            modules.push_back(std::make_unique<TimerFourModule>(state,9,0xbe,0xc4));
            modules.push_back(std::make_unique<TimerFourModule>(state,10,0xcf,0xd4));
            modules.push_back(std::make_unique<TimerFourModule>(state,11,0x39,0x39));
            modules.push_back(std::make_unique<TimerFourModule>(state,12,0x72,0x72));
            modules.push_back(std::make_unique<AdcModule>(state));
        }else{
            modules.push_back(std::make_unique<TimerTwoModule>(state,6,0xb0,0xb6));
            modules.push_back(std::make_unique<TimerTwoModule>(state,7,0x37,0x37));
            modules.push_back(std::make_unique<TimerTwoModule>(state,8,0x70,0x70));
            modules.push_back(std::make_unique<AdcModule>(state));
        }
        modules.push_back(std::make_unique<UsartModule>(state));
        if(m_model=="atmega32u4"){
            modules.push_back(std::make_unique<UsbModule>(state,0,0x49,0x49));
            modules.push_back(std::make_unique<UsbModule>(state,1,0x52,0x52));
            modules.push_back(std::make_unique<UsbModule>(state,2,0xd7,0xda));
            modules.push_back(std::make_unique<UsbModule>(state,3,0xe0,0xe3));
        }
        m_signals=state;return modules;
    }
    void startCheckedEpoch(uint64_t origin) override {
        auto s=m_signals.lock();if(!s || s->timerActive)throw std::runtime_error("AVR Timer0 epoch is absent or already active");
        // A new firmware execution starts its peripheral state at local zero,
        // even when the global circuit has advanced since the last execution.
        if(lq_avr_timer0_init(&s->timer,m_model.c_str()) || lq_avr_timer1_init(&s->timer1,m_model.c_str()) ||
            (m_model=="atmega32u4"?lq_avr_timer3_init(&s->timer3,m_model.c_str()):lq_avr_timer2_init(&s->timer2,m_model.c_str())))throw std::runtime_error("AVR timer epoch reset failed");
        s->origin=origin;s->timerActive=true;
        if(m_model=="atmega32u4" && lq_avr_timer4_init(&s->timer4,m_model.c_str()))throw std::runtime_error("AVR Timer4 epoch reset failed");
        if(m_model=="atmega32u4" && lq_avr_usb_init(&s->usb,m_model.c_str()))throw std::runtime_error("AVR USB epoch reset failed");
        auto uv=s->analogInputs(s->acceptedVoltage);
        if(lq_avr_adc_init(&s->adc,m_model.c_str()) || lq_avr_adc_channels_at(&s->adc,uv.data(),m_model=="atmega32u4"?14:6,0))throw std::runtime_error("AVR ADC epoch reset failed");
        if(lq_avr_usart_init(&s->usart,m_model.c_str()) || lq_avr_usart_input(&s->usart,true,(s->pads[2]&(1u<<s->rxBit()))!=0,0))throw std::runtime_error("AVR USART epoch reset failed");
        for(auto& q:s->usartMonitor)q.clear();
    }
    void stopCheckedEpoch() override {if(auto s=m_signals.lock())s->timerActive=false;}
    std::vector<CheckedIrq> sampleCheckedIrqs(uint64_t ns) override {
        auto s=m_signals.lock();if(!s || !s->timerActive)return {};
        auto adc=s->adc;auto usart=s->usart;
        if(lq_avr_adc_advance(&adc,s->cycleAt(ns)))throw std::runtime_error("AVR ADC IRQ time failed");
        if(lq_avr_usart_advance(&usart,s->cycleAt(ns)))throw std::runtime_error("AVR ADC/USART IRQ time failed");s->reserveUsart(usart);
        s->advanceTimers(ns);uint64_t levels=0,other=0;
        s->commitUsart(usart);s->adc=adc;
        if(lq_avr_timer0_irqs(&s->timer,&levels) || lq_avr_timer1_irqs(&s->timer1,&other))throw std::runtime_error("AVR timer IRQ sample failed");
        std::vector<CheckedIrq> result;
        for(auto line:s->timer.irq)result.push_back({line,bool(levels&(UINT64_C(1)<<line))});
        for(auto line:s->timer1.irq)if(line<64)result.push_back({line,bool(other&(UINT64_C(1)<<line))});
        if(m_model=="atmega32u4"){
            if(lq_avr_timer1_irqs(&s->timer3,&other))throw std::runtime_error("AVR Timer3 IRQ sample failed");
            for(auto line:s->timer3.irq)result.push_back({line,bool(other&(UINT64_C(1)<<line))});
            if(lq_avr_timer4_irqs(&s->timer4,&other))throw std::runtime_error("AVR Timer4 IRQ sample failed");
            for(auto line:{37u,38u,39u,40u})result.push_back({line,bool(other&(UINT64_C(1)<<line))});
            if(lq_avr_adc_irqs(&s->adc,&other))throw std::runtime_error("AVR ADC IRQ sample failed");
            result.push_back({28,bool(other)});
        }else{
            if(lq_avr_timer2_irqs(&s->timer2,&other))throw std::runtime_error("AVR Timer2 IRQ sample failed");
            for(auto line:{8u,6u,7u})result.push_back({line,bool(other&(UINT64_C(1)<<line))});
            if(lq_avr_adc_irqs(&s->adc,&other))throw std::runtime_error("AVR ADC IRQ sample failed");
            result.push_back({20,bool(other)});
        }
        if(lq_avr_usart_irqs(&s->usart,&other))throw std::runtime_error("AVR USART IRQ sample failed");
        const unsigned first=m_model=="atmega32u4"?24:17;
        for(unsigned line=first;line<first+3;++line)result.push_back({line,bool(other&(UINT64_C(1)<<line))});
        return result;
    }
    void acceptCheckedIrq(uint32_t line,uint64_t ns) override {
        auto s=m_signals.lock();if(!s)throw std::runtime_error("AVR timer IRQ source absent");
        if(m_model=="atmega32u4" && line==28){if(lq_avr_adc_accept_irq(&s->adc,line,s->cycleAt(ns)))throw std::runtime_error("AVR ADC IRQ acknowledgment failed");return;}
        if(m_model=="atmega32u4" && line>=37 && line<=40){if(lq_avr_timer4_accept_irq(&s->timer4,line,s->halfAt(ns)))throw std::runtime_error("AVR Timer4 IRQ acknowledgment failed");return;}
        const unsigned usartFirst=m_model=="atmega32u4"?24:17;
        if(line>=usartFirst && line<usartFirst+3){
            auto next=s->usart;if(lq_avr_usart_accept_irq(&next,line,s->cycleAt(ns)))throw std::runtime_error("AVR USART IRQ acknowledgment failed");s->commitUsart(next);return;
        }
        bool timer0=false;for(auto source:s->timer.irq)timer0|=source==line;
        bool timer1=false;for(auto source:s->timer1.irq)timer1|=source==line;
        const int status=timer0?lq_avr_timer0_accept_irq(&s->timer,line,s->cycleAt(ns)):
            timer1?lq_avr_timer1_accept_irq(&s->timer1,line,s->cycleAt(ns)):
            m_model=="atmega32u4"?lq_avr_timer1_accept_irq(&s->timer3,line,s->cycleAt(ns)):
            line==20?lq_avr_adc_accept_irq(&s->adc,line,s->cycleAt(ns)):lq_avr_timer2_accept_irq(&s->timer2,line,s->cycleAt(ns));
        if(status)throw std::runtime_error("AVR timer IRQ acknowledgment failed");
    }
    bool usesAcceptedInputs() const override {return true;}
    bool acceptInputs(uint64_t ns) override {
        auto state=m_signals.lock();if(!state)return false;auto& s=*state;
        if(s.observed && ns<s.accepted)throw std::runtime_error("AVR accepted input time moved backwards");
        bool changed=false;auto acceptedPads=s.pads;auto volts=s.acceptedVoltage;
        for(unsigned p=0;p<s.gpio.ports;++p){uint8_t pads=s.pads[p];
            for(unsigned b=0;b<8;++b)if((s.pending[p]&(1u<<b)) && s.stamped[p][b]<=ns){
                volts[p][b]=s.voltage[p][b];
                if(s.voltage[p][b]>=threshold)pads|=uint8_t(1u<<b);else pads&=uint8_t(~(1u<<b));}
            changed|=pads!=s.pads[p];acceptedPads[p]=pads;
        }
        if(s.timerActive){
            const auto before=s.adc.control;auto uv=s.analogInputs(volts);auto adc=s.adc;auto usart=s.usart;uint64_t oldIrqs=0,newIrqs=0;
            if(lq_avr_adc_channels_at(&adc,uv.data(),m_model=="atmega32u4"?14:6,s.cycleAt(ns)))throw std::runtime_error("AVR ADC accepted input time failed");
            if(lq_avr_usart_irqs(&usart,&oldIrqs) || lq_avr_usart_input(&usart,true,(acceptedPads[2]&(1u<<s.rxBit()))!=0,s.cycleAt(ns)) || lq_avr_usart_irqs(&usart,&newIrqs))throw std::runtime_error("AVR USART accepted input time failed");
            s.commitUsart(usart);
            s.adc=adc;changed|=before!=s.adc.control || oldIrqs!=newIrqs;
        }
        s.pads=acceptedPads;s.acceptedVoltage=volts;s.pending={};
        s.accepted=ns;s.observed=true;return changed;
    }
    bool acceptsCheckedDescriptor(std::span<const uint8_t> descriptor) const override {
        return descriptor.size()==m_descriptor.size() && std::equal(descriptor.begin(),descriptor.end(),m_descriptor.begin());
    }
    bool independentCheckedSessions() const override {return true;}
};
}
std::unique_ptr<IMcuAdapter> makeCheckedAvrGpioAdapter(std::span<const uint8_t> descriptor){return std::make_unique<Adapter>(descriptor);}
}
