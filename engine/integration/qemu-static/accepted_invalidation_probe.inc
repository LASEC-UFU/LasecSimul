    // Exercise the cache at the terminal accepted observation. Resuming the
    // older fixture after a standalone exit hits its pre-existing idle
    // catch-up refusal; that separate runtime gate is retained in evidence.
    static unsigned observations=0;
    if(++observations==2){
        auto need=[](bool good,const char* what){if(!good)throw std::runtime_error(what);};
        auto pc=[&]{uint64_t value=0;unsigned bits=0;need(!cpu->getReg(15,value,bits) && bits==32,"probe PC query");return value;};
        auto refill=[&]{need(!cpu->setIrq(0,false),"probe inactive IRQ");LqCpuIdleState idle{};need(!cpu->queryIdle(idle),"probe idle query");return idle;};
        const auto before=refill();need(before.sleeping,"probe requires accepted sleeping CPU");
        const auto original=pc();
        need(!cpu->setReg(15,(original+2)|1),"probe PC mutation");need(pc()==original+2,"probe observed obsolete PC");
        need(!cpu->setReg(15,original|1) && pc()==original,"probe PC restore");
        (void)refill();LqCpuClockState clock{},after{};
        need(!cpu->clock(clock) && !cpu->setFrequency(clock.frequency_hz,after),"probe frequency mutation");
        need(clock.now_ps==after.now_ps && clock.phase==after.phase && clock.denominator==after.denominator,"probe frequency changed accepted instant");
        (void)refill();need(cpu->setReg(999,0)!=0 && pc()==original,"probe failed mutation");
        const auto ready=refill();need(ready.sleeping,"probe requires fresh sleeping metadata");
        auto requester=cpu->makeExitRequester();bool requested=false;
        std::thread producer([&]{requested=requester();});producer.join();need(requested,"probe asynchronous exit refused");
        LqCpuIdleState wake{};need(!cpu->queryIdle(wake) && !wake.sleeping,"probe observed obsolete sleeping state");
        need(pc()==original,"probe asynchronous exit changed PC");
        std::fprintf(stderr,"acceptedInvalidationProbe=pc,frequency,failed-mutation,async-exit\n");
    }
