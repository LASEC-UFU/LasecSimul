// SPDX-License-Identifier: GPL-3.0-or-later
#include "CheckedMcuGroupIpc.hpp"
#include "session/SimulationSession.hpp"
#include <nlohmann/json.hpp>
#include <charconv>
namespace lasecsimul::app {
static uint32_t componentIndex(const nlohmann::json& value) {
    if(!value.is_string())throw std::invalid_argument("instanceId must be a decimal string");
    const auto text=value.get<std::string>();uint32_t index=0;
    const auto [end,error]=std::from_chars(text.data(),text.data()+text.size(),index);
    if(error!=std::errc{} || end!=text.data()+text.size() || text.empty())throw std::invalid_argument("invalid instanceId");
    return index;
}
ipc::OutgoingResponse loadCheckedMcuGroup(session::SimulationSession& session,const ipc::IncomingMessage& message) {
    ipc::OutgoingResponse response;response.id=message.id;
    try {
        const auto payload=nlohmann::json::parse(message.payloadJson);
        if(payload.value("backend",std::string{})!="lqemu-service")throw std::invalid_argument("group backend must be lqemu-service");
        if(payload.contains("gdbPort") || payload.contains("startPaused"))throw std::invalid_argument("group debugging is not supported");
        const auto& entries=payload.at("instances");
        if(!entries.is_array() || entries.empty() || entries.size()>2)throw std::invalid_argument("group needs one or two instances");
        std::vector<mcu::CheckedMcuFileLaunch> files;
        for(const auto& entry:entries){
            if(entry.contains("gdbPort") || entry.contains("startPaused"))throw std::invalid_argument("group debugging is not supported");
            mcu::CheckedFirmwareFile file;
            file.library=std::filesystem::u8path(entry.at("cpuLibrary").get<std::string>());
            file.descriptor=std::filesystem::u8path(entry.at("chipDescriptor").get<std::string>());
            file.firmware=std::filesystem::u8path(entry.at("firmwarePath").get<std::string>());
            const auto format=entry.value("firmwareFormat",std::string{"auto"});
            if(format=="elf")file.format=mcu::CheckedFirmwareFile::Format::Elf;
            else if(format=="bin")file.format=mcu::CheckedFirmwareFile::Format::Raw;
            else if(format!="auto")throw std::invalid_argument("invalid group firmware format");
            if(entry.contains("rawBase")){
                const auto& raw=entry["rawBase"];uint64_t base;
                if(raw.is_string()){
                    const auto text=raw.get<std::string>();size_t end=0;
                    if(text.empty() || text.front()=='-')throw std::invalid_argument("invalid rawBase");
                    base=std::stoull(text,&end,0);if(end!=text.size())throw std::invalid_argument("invalid rawBase");
                }else {if(!raw.is_number_unsigned())throw std::invalid_argument("invalid rawBase");base=raw.get<uint64_t>();}
                if(base>UINT32_MAX)throw std::invalid_argument("rawBase exceeds 32 bits");file.rawBase=static_cast<uint32_t>(base);
            }
            files.push_back({componentIndex(entry.at("instanceId")),std::move(file)});
        }
        const auto identities=session.loadCheckedMcuFirmwareFileGroup(files);
        auto results=nlohmann::json::array();
        for(size_t i=0;i<identities.size();++i){const auto& identity=identities[i];
            results.push_back({{"instanceId",std::to_string(files[i].componentIndex)},{"runtimeIdentity",{
                {"sessionExecutionId",std::to_string(identity.sessionExecutionId)},
                {"runtimeInstanceId",std::to_string(identity.runtimeInstanceId)},
                {"launchGeneration",std::to_string(identity.launchGeneration)}}}});
        }
        response.payloadJson=nlohmann::json{{"backend","lqemu-service"},{"debug",false},{"instances",results}}.dump();
    }catch(const std::exception& error){response.ok=false;response.error=std::string("loadMcuFirmwareGroup: ")+error.what();}
    return response;
}
}
