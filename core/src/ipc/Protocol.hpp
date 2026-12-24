#pragma once
#include <string>
#include <optional>
#include <utility>

namespace lasecsimul::ipc {

constexpr int PROTOCOL_VERSION = 2;

/** JSON text obtained exclusively from the typed encoder, never from a raw
 * request string. This permits embedding an already validated dump once. */
class JsonPayload {
public:
    const std::string& text() const noexcept { return m_text; }
private:
    explicit JsonPayload(std::string text) : m_text(std::move(text)) {}
    friend struct JsonPayloadEncoder;
    std::string m_text;
};

/** Mensagem recebida do cliente (Extension), após parse do JSON de linha. */
struct IncomingMessage {
    std::string id;
    std::string type;
    std::string payloadJson; // conteúdo bruto do campo "payload"
    int protocolVersion = 0;
};

/** Resposta enviada ao cliente. */
struct OutgoingResponse {
    std::string id;
    bool ok = true;
    std::string payloadJson; // JSON válido ou "" para objeto vazio
    std::string error;       // preenchido apenas quando ok == false
    std::optional<JsonPayload> encodedPayload; // alternative to payloadJson, not an additional field on the wire
};

} // namespace lasecsimul::ipc
