// SPDX-License-Identifier: GPL-3.0-or-later
#include "ipc/ResponseEncoding.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <stdexcept>
#include <type_traits>
#include <vector>

using namespace lasecsimul::ipc;
using nlohmann::json;
#define CHECK(test) do { if (!(test)) throw std::runtime_error("check failed: " #test); } while(false)
static_assert(!std::is_constructible_v<JsonPayload,std::string>);
static_assert(!std::is_default_constructible_v<JsonPayload>);

static std::string original(const OutgoingResponse& response) {
    json value;value["id"]=response.id;value["ok"]=response.ok;
    if(!response.payloadJson.empty())value["payload"]=json::parse(response.payloadJson);
    else if(response.ok)value["payload"]=json::object();
    if(!response.ok)value["error"]=response.error;
    return value.dump();
}
static void same(const json& payload,const std::string& id,bool ok) {
    OutgoingResponse legacy;legacy.id=id;legacy.ok=ok;legacy.error="failure\n\"\\";legacy.payloadJson=payload.dump();
    const auto expected=original(legacy);CHECK(encodeResponse(legacy)==expected);
    OutgoingResponse typed=legacy;typed.payloadJson.clear();typed.encodedPayload=JsonPayloadEncoder::encode(payload);
    const auto actual=encodeResponse(typed);CHECK(actual==expected);CHECK(actual.find('\n')==std::string::npos);CHECK(json::parse(actual)==json::parse(expected));
}
int main(){try{
    std::size_t cases=0;
    for(const json& value:std::vector<json>{nullptr,true,false,0,-1,std::numeric_limits<uint64_t>::max(),-0.0,1e-200,1e200,"",std::string("quote\" slash\\ newline\n nul\0end",29),std::string("utf8 \xc3\xa9 \xf0\x9f\x98\x80"),json::array({1,"x",nullptr}),json{{"nested",{{"a",1},{"b",2}}}}})
        for(bool ok:{false,true}){same(value,"id\"\\\n",ok);++cases;}
    for(int i=0;i<1000;++i){same(json{{"i",i},{"value",std::sin(i*.23)},{"text",std::string(i%97,'x')}},std::to_string(i),i%2==0);++cases;}
    for(bool ok:{false,true}){OutgoingResponse empty;empty.ok=ok;empty.error="error\r\n";CHECK(encodeResponse(empty)==original(empty));}
    OutgoingResponse raw;raw.payloadJson=" { \"dup\":1, \"dup\":2, \"array\": [ 1, 2 ] } \n";CHECK(encodeResponse(raw)==original(raw));
    for(const std::string invalid:{"{", "[1,]", "true false"}){raw.payloadJson=invalid;bool failed=false;try{(void)encodeResponse(raw);}catch(const json::exception&){failed=true;}CHECK(failed);}
    bool badUtf8=false;try{(void)JsonPayloadEncoder::encode(json(std::string("\xff",1)));}catch(const json::exception&){badUtf8=true;}CHECK(badUtf8);
    OutgoingResponse conflict;conflict.payloadJson="{}";conflict.encodedPayload=JsonPayloadEncoder::encode(json::object());bool rejected=false;try{(void)encodeResponse(conflict);}catch(const std::logic_error&){rejected=true;}CHECK(rejected);
    const json history={{"stateHex",std::string(2*(12+4096*16),'a')},{"generation",uint64_t{3}},{"fromSeq",0},{"toSeq",4096},{"sealedOnly",true}};
    same(history,"history",true);++cases;
    OutgoingResponse legacy;legacy.id="history";legacy.payloadJson=history.dump();OutgoingResponse typed;typed.id=legacy.id;typed.encodedPayload=JsonPayloadEncoder::encode(history);
    CHECK(encodeResponse(legacy)==encodeResponse(typed));std::vector<double> oldTimes,newTimes;volatile std::size_t sink=0;
    const auto measure=[&](const OutgoingResponse& response){const auto start=std::chrono::steady_clock::now();for(int i=0;i<200;++i){const auto text=encodeResponse(response);sink=sink+text.size()+static_cast<unsigned char>(text[text.size()/2]);}return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();};
    for(int i=0;i<7;++i){if(i%2){newTimes.push_back(measure(typed));oldTimes.push_back(measure(legacy));}else{oldTimes.push_back(measure(legacy));newTimes.push_back(measure(typed));}}
    std::sort(oldTimes.begin(),oldTimes.end());std::sort(newTimes.begin(),newTimes.end());
    std::printf("RESPONSE_ENCODING cases=%zu bytes=%zu legacyMedianMs=%.6f typedMedianMs=%.6f iterations=200 pairs=7 sink=%zu\n",cases,encodeResponse(typed).size(),oldTimes[3],newTimes[3],static_cast<std::size_t>(sink));
    std::puts("Response encoding: PASS (byte identity, frame escaping, legacy validation, typed provenance, conflicting representations)");return 0;
}catch(const std::exception& error){std::fprintf(stderr,"%s\n",error.what());return 1;}}
