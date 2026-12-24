// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "Protocol.hpp"
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace lasecsimul::ipc {
struct JsonPayloadEncoder {
    static JsonPayload encode(const nlohmann::json& value) { return JsonPayload(value.dump()); }
};

inline std::string encodeResponse(const OutgoingResponse& response) {
    nlohmann::json envelope;
    envelope["id"] = response.id;
    envelope["ok"] = response.ok;
    if (!response.ok) envelope["error"] = response.error;
    if (response.encodedPayload) {
        if (!response.payloadJson.empty()) throw std::logic_error("response has two payload representations");
        // Both strings came from json::dump(), including escaping and UTF-8
        // validation. The small envelope's remaining keys sort before payload.
        auto text = envelope.dump();
        text.pop_back();
        text.reserve(text.size() + response.encodedPayload->text().size() + 12);
        text += ",\"payload\":";
        text += response.encodedPayload->text();
        text += '}';
        return text;
    }
    // Preserve parsing, normalization and failure behavior for legacy callers
    // that supply arbitrary JSON text, including whitespace and duplicate keys.
    if (!response.payloadJson.empty()) envelope["payload"] = nlohmann::json::parse(response.payloadJson);
    else if (response.ok) envelope["payload"] = nlohmann::json::object();
    return envelope.dump();
}
} // namespace lasecsimul::ipc
