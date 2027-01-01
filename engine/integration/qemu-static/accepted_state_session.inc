    const LqAcceptedApi* acceptedApi=nullptr;
    LqAcceptedResponse acceptedState{};
    std::atomic<uint64_t> acceptedExitEpoch{0};
    uint64_t acceptedEpoch=0,acceptedSequence=0;
    uint64_t acceptedCalls=0,acceptedPcHits=0,acceptedIdleHits=0,acceptedCycleHits=0,acceptedRejected=0;
    bool acceptedValid=false,acceptedIdleValid=false,verifyAccepted=false,acceptedPrinted=false,acceptedDisabled=false;
    void rejectAccepted(const char* reason){
        acceptedValid=false;acceptedDisabled=true;++acceptedRejected;std::fprintf(stderr,"acceptedStateRejected=%s\n",reason);
    }
    static bool sameClock(const LqCpuClockState& a,const LqCpuClockState& b){
        return a.now_ps==b.now_ps && a.period_num==b.period_num && a.denominator==b.denominator && a.phase==b.phase && a.frequency_hz==b.frequency_hz;
    }
    void cacheIdle(const LqCpuIdleState& idle){
        if(acceptedValid && acceptedEpoch==acceptedExitEpoch.load(std::memory_order_acquire)){acceptedState.idle=idle;acceptedIdleValid=true;}
    }
    bool acceptedUsable(bool withIdle=false){
        if(!acceptedValid || (withIdle && !acceptedIdleValid) || acceptedEpoch!=acceptedExitEpoch.load(std::memory_order_acquire))return false;
        if(verifyAccepted){
            LqCpuIdleState idle{};uint64_t pc=0,cycles=0;unsigned bits=0;
            if(api->get_reg(cpu,15,&pc,&bits) || api->cycles(cpu,&cycles) || (withIdle && (!idleApi || idleApi->query(cpu,&idle))) ||
               pc!=acceptedState.pc || bits!=acceptedState.pc_bits || cycles!=acceptedState.cycles ||
               (withIdle && (!sameClock(idle.own,acceptedState.idle.own) || idle.deadline_ps!=acceptedState.idle.deadline_ps || idle.sleeping!=acceptedState.idle.sleeping))){
                rejectAccepted("accepted metadata differs from separate native queries");return false;}
        }
        return true;
    }
    int invokeAccepted(LqAcceptedRequest request,LqAcceptedResponse& response){
        acceptedValid=false;const auto epoch=acceptedExitEpoch.load(std::memory_order_acquire);
        request.struct_size=sizeof(request);request.version=1;++acceptedCalls;
        if(acceptedDisabled){
            const auto size=uint32_t(sizeof(response.receipt));auto* out=&response.receipt;
            switch(request.operation){
            case LQ_ACCEPTED_EXECUTE:return liveApi->execute(cpu,request.flags,request.budget,request.accepted,request.revision,size,out);
            case LQ_ACCEPTED_RESOLVE:return liveApi->resolve(cpu,request.token,request.flags,request.accepted,request.revision,size,out);
            case LQ_ACCEPTED_RECOVER:return ingressApi->recover(cpu,request.token,request.cutoff,request.accepted,request.revision,size,out);
            case LQ_ACCEPTED_WRITE:return ingressApi->write(cpu,request.address,request.data,request.length,request.accepted,request.revision,size,out);
            case LQ_ACCEPTED_IRQ:return ingressApi->irq(cpu,request.address,request.length,request.accepted,request.revision,size,out);
            case LQ_ACCEPTED_IDLE:return api->idle(cpu,request.budget,&response.idle_result);
            default:return -EINVAL;
            }
        }
        const int rc=acceptedApi->invoke(cpu,&request,sizeof(response),&response);if(rc)return rc;
        if(response.struct_size!=sizeof(response) || response.version!=1 || response.instance!=uint64_t(reinterpret_cast<uintptr_t>(cpu)) ||
           response.sequence<=acceptedSequence){rejectAccepted("accepted metadata identity or sequence invalid");return 0;}
        acceptedSequence=response.sequence;
        const auto revision=request.revision+uint64_t(request.operation==LQ_ACCEPTED_WRITE || request.operation==LQ_ACCEPTED_IRQ);
        if(response.valid && ((response.valid&~(LQ_ACCEPTED_BASIC|LQ_ACCEPTED_IDLE_STATE)) || !(response.valid&LQ_ACCEPTED_BASIC) || response.state_status || response.pc_bits!=32 || response.revision!=revision ||
           response.receipt.token || response.receipt.stage==LQ_LIVE_ACTIVE || response.receipt.prepare_status || response.receipt.run_status<0 ||
           (request.operation!=LQ_ACCEPTED_IDLE && (response.cycles!=response.receipt.end_cycles ||
               ((response.valid&LQ_ACCEPTED_IDLE_STATE) && !sameClock(response.idle.own,response.receipt.own)))))){
            rejectAccepted("accepted metadata revision or phase invalid");return 0;}
        acceptedState=response;acceptedEpoch=epoch;acceptedIdleValid=(response.valid&LQ_ACCEPTED_IDLE_STATE)!=0;
        acceptedValid=response.valid && epoch==acceptedExitEpoch.load(std::memory_order_acquire);
        return 0;
    }
