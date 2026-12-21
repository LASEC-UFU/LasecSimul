#include <cstdio>
#include <cstring>
#include <vector>

#include "app/InstrumentHistoryFilter.hpp"
#include "session/InstrumentHistoryCaptures.hpp"

using namespace lasecsimul::app;

namespace {
int failures = 0;
#define CHECK(expr, message) do { if (!(expr)) { std::fprintf(stderr, "FALHOU: %s -- %s\n", message, #expr); ++failures; } } while (false)

/** Estado no layout do Oscope: 2 canais, `count` amostras a cada 10 ns começando em `start`. */
std::vector<uint8_t> scope(uint32_t count, uint64_t start) {
    std::vector<uint8_t> bytes(2 * 8 + 4 + static_cast<size_t>(count) * 16 * 2);
    const double latest[2] = {1.5, -2.5};
    std::memcpy(bytes.data(), latest, 16);
    std::memcpy(bytes.data() + 16, &count, 4);
    for (uint32_t channel = 0; channel < 2; ++channel)
        for (uint32_t i = 0; i < count; ++i) {
            const uint64_t t = start + i * 10;
            const double v = channel * 100.0 + i;
            uint8_t* at = bytes.data() + 20 + (static_cast<size_t>(channel) * count + i) * 16;
            std::memcpy(at, &t, 8);
            std::memcpy(at + 8, &v, 8);
        }
    return bytes;
}
} // namespace

static void retentionCredits() {
    using namespace lasecsimul::session;
    InstrumentHistorySnapshot source;
    source.state={1,2,3};
    source.stats.generation=7;source.stats.bufferedSamples=1;
    source.stats.toSeq=source.stats.sealedToSeq=1;
    source.stats.latestNs=10;source.stats.sampleIntervalNs=5;
    uint64_t now=10;
    InstrumentHistoryCaptures captures(128);
    const auto subscribe=[&](uint32_t component) {
        return captures.subscribe(component,4,64,[&] {return source.stats;},[&] {return source;},[&] {return now;},false);
    };
    const auto first=subscribe(1);
    CHECK(captures.advanceLimit(now,now)==25, "credits bound the producer at the exact last free row");
    CHECK(!captures.acknowledge(first.id,7,1), "ACK cannot precede delivery");
    const auto initial=captures.view(first.id);
    CHECK(initial.ready && !initial.closed && initial.startSeq==0, "accepted frame activates a pending lease");
    captures.delivered(first.id,7,0,1);
    source.stats.bufferedSamples=4;source.stats.toSeq=4;source.stats.sealedToSeq=3;source.stats.latestNs=now=25;
    CHECK(captures.advanceLimit(now,now)==now, "full unacknowledged ring stops at its last row");
    captures.view(first.id);
    CHECK(captures.advanceLimit(now,now)==now, "reading never releases capacity");
    bool rejected=false;
    try {first.guard->beforeRecord(7,4,now);} catch(const std::logic_error&) {rejected=true;}
    CHECK(rejected, "overwrite invariant rejects an unacknowledged row");
    const auto second=subscribe(1);
    captures.advanceLimit(now,now);
    CHECK(captures.view(second.id).startSeq==1, "new full-ring capture reserves a same-instant slot");
    CHECK(captures.reservedBytes()==64, "multiple readers share one bounded epoch reservation");
    captures.delivered(first.id,7,1,3);
    CHECK(captures.acknowledge(first.id,7,3), "delivered prefix releases first reader credits");
    CHECK(captures.advanceLimit(now,now)==30, "slowest reader determines producer horizon");
    CHECK(!captures.acknowledge(second.id,7,3), "one reader cannot ACK another reader delivery");
    captures.delivered(second.id,7,1,3);
    CHECK(captures.acknowledge(second.id,7,2) && captures.acknowledge(second.id,7,2), "ACK retries are idempotent");
    CHECK(!captures.acknowledge(second.id,6,3) && !captures.acknowledge(second.id,7,1), "stale epoch and backward ACK rejected");
    CHECK(captures.advanceLimit(now,now)==35, "minimum acknowledged cursor controls free rows");
    rejected=false;
    try {first.guard->beforeRecord(7,4,now+1);} catch(const std::logic_error&) {rejected=true;}
    CHECK(rejected, "guard rejects timestamps beyond accepted Core time");
    first.guard->changingHistory();
    source.state={9};source.stats.generation=8;source.stats.toSeq=0;
    const auto closed=captures.view(first.id);
    CHECK(closed.closed && closed.snapshot->state==std::vector<uint8_t>({1,2,3}) &&
        closed.snapshot->stats.sealedToSeq==4 && closed.snapshot->stats.generation==7,
        "reset freezes the old generation and seals its mutable tail before mutation");
    CHECK(!captures.advanceLimit(now,now), "closed capture no longer holds producer");
    captures.delivered(first.id,7,3,4);
    CHECK(captures.acknowledge(first.id,7,4), "closed tail remains deliverable and acknowledgeable");
    const auto replacement=subscribe(1);
    CHECK(replacement.id!=first.id && captures.reservedBytes()==128, "replacement ID is distinct while old capture remains readable");
    rejected=false;
    try {subscribe(2);} catch(const std::runtime_error&) {rejected=true;}
    CHECK(rejected, "retained old epochs count toward ResourceBudget");
    CHECK(captures.unsubscribe(first.id) && captures.reservedBytes()==128, "one remaining reader retains old epoch");
    CHECK(captures.unsubscribe(second.id) && captures.reservedBytes()==64, "last unsubscribe releases frozen epoch memory");
    CHECK(!captures.unsubscribe(first.id), "unsubscribe retry is harmless");
    captures.closeComponent(1);
    CHECK(captures.view(replacement.id).closed, "component removal keeps capture readable");
    captures.unsubscribe(replacement.id);
    CHECK(captures.reservedBytes()==0, "all reservations returned after disposal");
    source.stats={};source.state={};
    const auto pending=subscribe(3);
    CHECK(captures.advanceLimit(0,0)==1 && !captures.view(pending.id).ready, "empty instrument progresses one bounded period without deadlocking initialization");
    captures.closeAll();
    CHECK(captures.view(pending.id).ready && captures.view(pending.id).closed, "stop closes even empty pending capture");
    captures.unsubscribe(pending.id);
    const auto keyed=captures.subscribe(4,4,64,[&]{return source.stats;},[&]{return source;},[&]{return now;},false,"stable-key");
    const auto retry=captures.subscribe(4,4,64,[&]{return source.stats;},[&]{return source;},[&]{return now;},false,"stable-key");
    CHECK(keyed.id==retry.id && !retry.created && captures.reservedBytes()==64, "lost registration response can be retried by key without a second lease");
    rejected=false;
    try {captures.subscribe(5,4,64,[&]{return source.stats;},[&]{return source;},[&]{return now;},false,"stable-key");}
    catch(const std::invalid_argument&) {rejected=true;}
    CHECK(rejected, "capture key cannot be rebound to a different component");
    CHECK(captures.unsubscribe(std::string("stable-key")) && captures.reservedBytes()==0, "key cancellation works without knowing the returned subscription ID");
    CHECK(!captures.unsubscribe(std::string("stable-key")), "key cancellation retries are idempotent");

    InstrumentHistoryCaptures admission(256);
    source.state={1};source.stats={};source.stats.generation=12;source.stats.sampleIntervalNs=10;
    source.stats.fromSeq=100;source.stats.toSeq=104;source.stats.sealedToSeq=103;
    source.stats.bufferedSamples=4;source.stats.latestNs=100;
    now=100;
    const auto limited=[&](uint32_t component,uint64_t through) {
        return admission.subscribe(component,4,64,[&]{return source.stats;},[&]{return source;},[&]{return now;},false,"",through);
    };
    const auto immediate=limited(8,125);
    CHECK(admission.hasPending(), "registration starts pending before owner admission");
    CHECK(admission.advanceLimit(100,100,125)==130, "initial free slots cover all prior issued work");
    const auto admitted=admission.view(immediate.id);
    CHECK(admitted.ready && admitted.startSeq==103 && admitted.requiredUntilNs==125,
          "full-ring admission retains newest row and reserves three slots instead of one");
    CHECK(!admission.hasPending(), "ready subscriptions leave the pending admission set");
    source.stats.fromSeq=103;source.stats.toSeq=107;source.stats.sealedToSeq=106;
    source.stats.latestNs=now=130;
    CHECK(admission.advanceLimit(130,130,132)==132,
          "whole-cycle completion can catch up inside the interval before the next protected sample");
    bool crossed=false;
    try {admission.advanceLimit(130,130,140);} catch(const std::logic_error&) {crossed=true;}
    CHECK(crossed,"already issued work cannot cross the next protected acquisition");
    admission.unsubscribe(immediate.id);
    source.stats.fromSeq=100;source.stats.toSeq=104;source.stats.sealedToSeq=103;
    source.stats.latestNs=now=100;
    const auto delayed=limited(8,150);
    CHECK(admission.advanceLimit(100,100,150)==150 && !admission.view(delayed.id).ready,
          "capture stays pending when outstanding work exceeds its complete recording window");
    CHECK(!admission.acknowledge(delayed.id,12,104), "pending admission cannot acknowledge prehistory");
    source.stats.fromSeq=102;source.stats.toSeq=106;source.stats.sealedToSeq=105;source.stats.latestNs=now=120;
    CHECK(admission.advanceLimit(120,119,150)==150 && !admission.view(delayed.id).ready,
          "an open proposal cannot activate retention before its accepted frame");
    CHECK(admission.advanceLimit(120,120,155)==155 && !admission.view(delayed.id).ready,
          "a newly proven frontier is included while admission is pending");
    source.stats.fromSeq=103;source.stats.toSeq=107;source.stats.sealedToSeq=106;source.stats.latestNs=now=130;
    CHECK(admission.advanceLimit(130,130,155)==160 && admission.view(delayed.id).ready,
          "admission activates only when reserved capacity covers the complete issued frontier");
    CHECK(admission.view(delayed.id).startSeq==106, "admission never promises discarded prehistory");
    admission.unsubscribe(delayed.id);CHECK(!admission.hasPending(), "pending/ready accounting drains on disposal");
    source.stats={};source.stats.generation=13;source.stats.sampleIntervalNs=10;
    const auto empty=limited(9,0);
    CHECK(admission.advanceLimit(0,0)==10 && admission.advanceLimit(10,10)==20,
          "uninitialized capture can progress while recording each granted period for later admission");
    source.stats.bufferedSamples=1;source.stats.fromSeq=0;source.stats.toSeq=1;source.stats.sealedToSeq=0;source.stats.latestNs=10;
    CHECK(admission.advanceLimit(10,10)==40 && admission.view(empty.id).requiredUntilNs==20,
          "first acquired data accounts for initialization permission already published");
    admission.unsubscribe(empty.id);CHECK(!admission.hasPending(), "last admitted subscription releases pending bookkeeping");

}

int main() {
    const auto sliced=sliceInstrumentHistory(scope(4,0),false,2,1,2,4);
    uint32_t slicedCount=0;std::memcpy(&slicedCount,sliced.data()+16,4);
    double slicedSecond=0;std::memcpy(&slicedSecond,sliced.data()+20+2*16+8,8);
    CHECK(slicedCount==2 && slicedSecond==101,"sequence slice keeps channel-major analog alignment");
    const auto zero=sliceInstrumentHistory(scope(4,0),false,2,0,1,4);
    uint64_t zeroTime=1;std::memcpy(&zeroTime,zero.data()+20,8);
    CHECK(zeroTime==0,"sequence slicing includes t=0");
    std::vector<uint8_t> packed;
    const auto put=[&](const auto& value) {const auto* bytes=reinterpret_cast<const uint8_t*>(&value);packed.insert(packed.end(),bytes,bytes+sizeof(value));};
    put(uint32_t{1});put(uint32_t{0x3256414c});put(uint16_t{2});put(uint16_t{1});
    for(uint16_t value:{1,1,1,64,63,0}) put(value);
    put(uint8_t{1});put(uint8_t{0});packed.insert(packed.end(),{'x','x','x'});put(uint32_t{4});
    const uint64_t wide=0x8000000000000011ull;
    for(uint64_t i=0;i<4;++i) {put(i*1000);put(wide+i);}
    const auto selected=sliceInstrumentHistory(packed,true,1,1,2,4);
    uint64_t exact=0;std::memcpy(&exact,selected.data()+selected.size()-8,8);
    CHECK(exact==wide+2 && selected.size()==packed.size()-32,"64-bit packed digital values remain exact through slices");
    unsigned rejected=0;
    try {sliceInstrumentHistory(packed,true,2,0,1,4);} catch(const std::invalid_argument&){++rejected;}
    auto truncated=packed;truncated.pop_back();
    try {sliceInstrumentHistory(truncated,true,1,0,1,4);} catch(const std::invalid_argument&){++rejected;}
    try {sliceInstrumentHistory(packed,true,1,3,2,4);} catch(const std::invalid_argument&){++rejected;}
    try {sliceInstrumentHistory(packed,true,1,0,1,5);} catch(const std::invalid_argument&){++rejected;}
    CHECK(rejected==4,"malformed shape, length, cursor and frame metadata are rejected");
    std::puts("INSTRUMENT_SLICE analog=1 zero=1 packed64=1 rejected=4");
    const std::vector<uint8_t> full = scope(512, 1000);
    const auto all = filterChannelHistorySince(full, 2, 0);
    CHECK(all && all->bytes == full && all->latestNs == 1000 + 511 * 10, "since = 0 devolve o histórico inteiro");

    const auto tail = filterChannelHistorySince(full, 2, 1000 + 500 * 10);
    CHECK(tail.has_value(), "filtra estado bem formado");
    uint32_t kept = 0;
    std::memcpy(&kept, tail->bytes.data() + 16, 4);
    CHECK(kept == 11 && tail->bytes.size() == 20 + 11 * 16 * 2, "só as 11 amostras posteriores ao instante");
    double firstOfSecondChannel = 0;
    std::memcpy(&firstOfSecondChannel, tail->bytes.data() + 20 + 11 * 16 + 8, 8);
    CHECK(firstOfSecondChannel == 100.0 + 501, "o corte é o mesmo índice em todos os canais");
    double latest = 0;
    std::memcpy(&latest, tail->bytes.data() + 8, 8);
    CHECK(latest == -2.5, "cabeçalho (última leitura) preservado");

    const auto none = filterChannelHistorySince(full, 2, 1u << 30);
    std::memcpy(&kept, none->bytes.data() + 16, 4);
    CHECK(none && kept == 512 && none->latestNs < (1u << 30), "clock rewind returns the whole new-epoch buffer and its lower latest timestamp");

    // Parar + Executar: o buffer guarda a execução anterior e recebe amostras com t pequeno depois dela.
    std::vector<uint8_t> restarted = scope(512, 1000);
    for (uint32_t channel = 0; channel < 2; ++channel)
        for (uint32_t i = 500; i < 512; ++i) {
            const uint64_t t = (i - 500) * 10;
            std::memcpy(restarted.data() + 20 + (static_cast<size_t>(channel) * 512 + i) * 16, &t, 8);
        }
    const auto again = filterChannelHistorySince(restarted, 2, 1000 + 499 * 10);
    CHECK(again && again->latestNs == 110, "latestNs = última gravada (não o máximo): o relógio que voltou aparece");
    kept = 0;
    if (again) std::memcpy(&kept, again->bytes.data() + 16, 4);
    CHECK(again && kept == 512, "depois do rewind devolve o buffer inteiro da nova época para substituir o cursor antigo");
    const auto afterRestart = filterChannelHistorySince(restarted, 2, 50);
    std::memcpy(&kept, afterRestart->bytes.data() + 16, 4);
    CHECK(afterRestart && kept == 6, "depois do recomeço, só as amostras posteriores à última <= since");

    std::vector<uint8_t> broken = full;
    broken.pop_back();
    CHECK(!filterChannelHistorySince(broken, 2, 0), "layout que não bate devolve nullopt");
    CHECK(!filterChannelHistorySince(full, 3, 0), "contagem de canais errada devolve nullopt");

    retentionCredits();
    if (failures == 0) std::puts("InstrumentHistoryFilterTest: OK; retention credits: OK");
    return failures == 0 ? 0 : 1;
}
