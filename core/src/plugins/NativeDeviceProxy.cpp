#include "NativeDeviceProxy.hpp"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <stdexcept>
#include "PluginWatchdog.hpp"

namespace lasecsimul::plugins {

namespace {

// pin_write/pin_write_analog (ver stamp()): mesma ordem de grandeza de Rail::kRailConductance --
// "baixa impedância" o bastante pra fixar o nó, sem deixar a matriz mal-condicionada.
constexpr double kDigitalDriveConductance = 1e9;
constexpr double kDigitalHighVolts = 5.0;

struct AbiMatrixContext {
    MnaMatrixView* matrix;
    const ComponentMeta* meta;
};

const Pin& pinByIndex(const AbiMatrixContext* ctx, uint32_t index) {
    if (!ctx || !ctx->meta) {
        throw std::runtime_error("contexto ABI invalido para stamp nativo");
    }
    if (index >= ctx->meta->pins.size()) {
        throw std::out_of_range("indice de pino nativo fora do intervalo");
    }
    return ctx->meta->pins[index];
}

void abiAddConductance(void* opaque, uint32_t pinA, uint32_t pinB, double siemens) {
    auto* ctx = static_cast<AbiMatrixContext*>(opaque);
    ctx->matrix->addConductance(pinByIndex(ctx, pinA), pinByIndex(ctx, pinB), siemens);
}

void abiAddVoltageSource(void* opaque, uint32_t pinA, uint32_t pinB, double volts) {
    auto* ctx = static_cast<AbiMatrixContext*>(opaque);
    ctx->matrix->addVoltageSource(pinByIndex(ctx, pinA), pinByIndex(ctx, pinB), volts);
}

double abiGetNodeVoltage(void* opaque, uint32_t pin) {
    auto* ctx = static_cast<AbiMatrixContext*>(opaque);
    return ctx->matrix->getNodeVoltage(pinByIndex(ctx, pin));
}

void abiAddConductanceToGround(void* opaque, uint32_t pin, double siemens) {
    auto* ctx = static_cast<AbiMatrixContext*>(opaque);
    ctx->matrix->addConductanceToGround(pinByIndex(ctx, pin), siemens);
}

void abiAddCurrentToGround(void* opaque, uint32_t pin, double amperes) {
    auto* ctx = static_cast<AbiMatrixContext*>(opaque);
    ctx->matrix->addCurrentToGround(pinByIndex(ctx, pin), amperes);
}

PropertyValue readAbiPropertyValue(const LsdnPropertyValue& value) {
    switch (value.kind) {
        case LSDN_PROPERTY_NUMBER:
            return value.number_value;
        case LSDN_PROPERTY_BOOL:
            return value.bool_value != 0;
        case LSDN_PROPERTY_POINT:
            return PropertyPoint{value.point_value.x, value.point_value.y};
        case LSDN_PROPERTY_STRING:
        default:
            return std::string(value.string_value ? value.string_value : "");
    }
}

bool writeAbiPropertyValue(const PropertyValue& value, LsdnPropertyValue* outValue) {
    if (!outValue) return false;
    std::memset(outValue, 0, sizeof(*outValue));

    if (const double* number = std::get_if<double>(&value)) {
        outValue->kind = LSDN_PROPERTY_NUMBER;
        outValue->number_value = *number;
        return true;
    }
    if (const std::string* text = std::get_if<std::string>(&value)) {
        outValue->kind = LSDN_PROPERTY_STRING;
        outValue->string_value = text->c_str();
        return true;
    }
    if (const bool* flag = std::get_if<bool>(&value)) {
        outValue->kind = LSDN_PROPERTY_BOOL;
        outValue->bool_value = *flag ? 1 : 0;
        return true;
    }
    if (const PropertyPoint* point = std::get_if<PropertyPoint>(&value)) {
        outValue->kind = LSDN_PROPERTY_POINT;
        outValue->point_value = LsdnPropertyPoint{point->x, point->y};
        return true;
    }
    return false;
}

PropertyValueKind schemaKindFromValue(const PropertyValue& value) {
    if (std::holds_alternative<double>(value)) return PropertyValueKind::Number;
    if (std::holds_alternative<bool>(value)) return PropertyValueKind::Bool;
    if (std::holds_alternative<PropertyPoint>(value)) return PropertyValueKind::Point;
    return PropertyValueKind::String;
}

} // namespace

LsdnMatrixView NativeDeviceProxy::toAbiView(void* context) {
    return LsdnMatrixView{
        /*opaque*/ context,
        /*add_conductance*/ &abiAddConductance,
        /*add_voltage_source*/ &abiAddVoltageSource,
        /*get_node_voltage*/ &abiGetNodeVoltage,
        /*add_conductance_to_ground*/ &abiAddConductanceToGround,
        /*add_current_to_ground*/ &abiAddCurrentToGround,
    };
}

NativeDeviceProxy::~NativeDeviceProxy() {
    std::lock_guard<std::recursive_mutex> lock(m_deviceMutex);
    // Antes do destroy: um post_step postado e ainda não iniciado nunca roda sobre um handle
    // destruído.
    m_postStepWatchdog.shutdown();
    if (m_module && m_handle) {
        m_module->deviceVTable()->destroy(m_handle);
    }
}

void NativeDeviceProxy::stamp(MnaMatrixView& matrix) {
    std::lock_guard<std::recursive_mutex> lock(m_deviceMutex);
    // Síncrono e sem watchdog de propósito: stamp() roda inline na mesma iteração do MnaSolver,
    // sem cosimulação (.spec/archive/legacy-v2/lasecsimul-native-devices.spec seção 10) -- um timeout aqui não tem
    // fallback seguro de "último valor conhecido" (a contribuição na matriz desta rodada já teria
    // que existir ou não, não dá pra adiar). CrashGuard ainda protege contra crash (não contra
    // travamento), igual ao comportamento já existente.
    // Bug real de desempenho encontrado 2026-07-20 revisando a arquitetura do Core: AbiMatrixContext
    // é só dois ponteiros (POD trivial, sem destrutor) -- não precisa de heap. std::make_unique aqui
    // pagava uma alocação por stamp() de TODO dispositivo baseado em plugin, mesma classe do bug do
    // getenv() cacheado no adaptador ESP32. Variável local basta: seu endereço é estável durante todo
    // o escopo de stamp() (onde toAbiView()/CrashGuard::call() a usam), e a limpeza em caso de exceção
    // é automática (desenrolamento de pilha), sem nada real pra liberar.
    AbiMatrixContext context{&matrix, &m_meta};
    LsdnMatrixView view = toAbiView(&context);
    const bool ok = CrashGuard::call(m_meta.typeId, [&] { m_module->deviceVTable()->stamp(m_handle, &view); });
    if (!ok) m_health = PluginHealthStatus::Faulted;

    // pin_write/pin_write_analog (ver device_abi.h LsdnHostApi): camada ergonômica por cima da
    // MESMA matriz -- fonte de baixa impedância pro nível pedido. Persistente (não limpa depois):
    // GPIO real fica no nível até alguém escrever de novo, igual Rail/VoltSource já fazem.
    for (const auto& [pinIndex, level] : m_hostContext->pendingDigitalDrive) {
        if (pinIndex >= m_meta.pins.size()) continue;
        matrix.addConductanceToGround(m_meta.pins[pinIndex], kDigitalDriveConductance);
        matrix.addCurrentToGround(m_meta.pins[pinIndex], (level ? kDigitalHighVolts : 0.0) * kDigitalDriveConductance);
    }
    for (const auto& [pinIndex, volts] : m_hostContext->pendingAnalogDrive) {
        if (pinIndex >= m_meta.pins.size()) continue;
        matrix.addConductanceToGround(m_meta.pins[pinIndex], kDigitalDriveConductance);
        matrix.addCurrentToGround(m_meta.pins[pinIndex], volts * kDigitalDriveConductance);
    }

    // pin_read: cache da tensão de CADA pino nesta stamp() -- pra ler fora de stamp() (on_event/
    // post_step), sem disparar solve novo (mesmo princípio de current()/getBranchCurrent).
    for (uint32_t pinIndex = 0; pinIndex < m_meta.pins.size(); ++pinIndex) {
        m_hostContext->lastPinVoltage[pinIndex] = matrix.getNodeVoltage(m_meta.pins[pinIndex]);
    }
}

void NativeDeviceProxy::postStep(uint64_t timeNs) {
    std::lock_guard<std::recursive_mutex> lock(m_deviceMutex);
    if (m_health == PluginHealthStatus::Faulted) return;

    // Tudo por valor: a chamada pode começar ou terminar na thread reservada depois de um TimedOut
    // (ver PluginWatchdog). O módulo vai junto pra o binário continuar carregado até ela voltar.
    const WatchdogOutcome outcome = m_postStepWatchdog.run(
        m_meta.stepTimeoutMs,
        [module = m_module, handle = m_handle, timeNs] { module->deviceVTable()->post_step(handle, timeNs); });

    switch (outcome) {
        case WatchdogOutcome::Completed:
            m_consecutiveTimeouts = 0;
            m_health = PluginHealthStatus::Ok;
            break;
        case WatchdogOutcome::Crashed:
            m_health = PluginHealthStatus::Faulted;
            break;
        case WatchdogOutcome::TimedOut:
            // zero-order hold: o macropasso segue com o último valor conhecido do device. A thread
            // reservada continua na chamada (nunca terminada à força); as próximas esperam ela
            // liberar em vez de entrar de novo no plugin -- ver PluginWatchdog/seção 13.
            m_consecutiveTimeouts++;
            m_health = m_consecutiveTimeouts >= kMaxConsecutiveTimeouts
                ? PluginHealthStatus::Faulted
                : PluginHealthStatus::Lagging;
            break;
    }
    // Faulted nunca mais recebe post_step: libera a thread (presa, ela é desanexada -- item 3).
    if (m_health == PluginHealthStatus::Faulted) m_postStepWatchdog.shutdown();
}

void NativeDeviceProxy::onEvent(const ComponentEvent& event) {
    std::lock_guard<std::recursive_mutex> lock(m_deviceMutex);
    if (m_health == PluginHealthStatus::Faulted) return;
    LsdnEvent abiEvent{};
    abiEvent.tag = event.tag;
    abiEvent.a = event.a;
    abiEvent.b = event.b;
    abiEvent.c = event.c;
    const bool ok = CrashGuard::call(m_meta.typeId, [&] { m_module->deviceVTable()->on_event(m_handle, &abiEvent); });
    if (!ok) m_health = PluginHealthStatus::Faulted;
}

bool NativeDeviceProxy::supportsI2cTransfer() const {
    std::lock_guard<std::recursive_mutex> lock(m_deviceMutex);
    return m_module && m_module->deviceVTable()->i2c_transfer != nullptr &&
           m_health != PluginHealthStatus::Faulted;
}

std::optional<uint32_t> NativeDeviceProxy::i2cPinIndex(bool sda) const {
    const std::string_view wanted = sda ? "sda" : "scl";
    const auto& pins = m_hostContext->declaredPins;
    for (uint32_t i = 0; i < pins.size(); ++i) {
        std::string id = pins[i].id;
        std::transform(id.begin(), id.end(), id.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (id == wanted) return i;
    }
    return std::nullopt;
}

I2cTransferResult NativeDeviceProxy::transferI2c(const I2cTransfer& transfer) {
    std::lock_guard<std::recursive_mutex> lock(m_deviceMutex);
    I2cTransferResult result{};
    if (!supportsI2cTransfer()) return result;
    LsdnI2cTransfer request{};
    request.address = transfer.address;
    request.read = transfer.read ? 1 : 0;
    request.start = transfer.start ? 1 : 0;
    request.stop = transfer.stop ? 1 : 0;
    request.tx_data = transfer.txData;
    request.tx_size = transfer.txSize;
    request.rx_data = transfer.rxData;
    request.rx_size = transfer.rxSize;
    request.period_ns = transfer.periodNs;
    LsdnI2cTransferResult response{};
    response.first_nack = LSDN_I2C_NO_NACK;
    uint32_t accepted = 0;
    const bool ok = CrashGuard::call(m_meta.typeId, [&] {
        accepted = m_module->deviceVTable()->i2c_transfer(m_handle, &request, &response);
    });
    if (!ok) {
        m_health = PluginHealthStatus::Faulted;
        return result;
    }
    result.handled = accepted != 0 && response.handled != 0;
    result.addressAck = response.address_ack != 0;
    result.firstNack = response.first_nack;
    result.rxSize = response.rx_size;
    result.stretchNs = response.stretch_ns;
    return result;
}

std::optional<uint8_t> NativeDeviceProxy::i2cWriteAddress() const {
    std::lock_guard<std::recursive_mutex> lock(m_deviceMutex);
    if (!m_module || m_module->abiMinor() < 4 || m_health == PluginHealthStatus::Faulted) return std::nullopt;
    const LsdnDeviceVTable* vtable = m_module->deviceVTable();
    if (!vtable->i2c_write_address) return std::nullopt;
    uint8_t address = 0;
    uint32_t known = 0;
    const bool ok = CrashGuard::call(m_meta.typeId, [&] { known = vtable->i2c_write_address(m_handle, &address); });
    return ok && known != 0 ? std::optional<uint8_t>(address) : std::nullopt;
}

bool NativeDeviceProxy::i2cAnswersAlone() const {
    std::lock_guard<std::recursive_mutex> lock(m_deviceMutex);
    // O slot só existe na vtable de um plugin de minor >= 5.
    if (!m_module || m_module->abiMinor() < 5 || m_health == PluginHealthStatus::Faulted) return false;
    const LsdnDeviceVTable* vtable = m_module->deviceVTable();
    if (!vtable->i2c_answers_alone) return false;
    uint32_t alone = 0;
    const bool ok = CrashGuard::call(m_meta.typeId, [&] { alone = vtable->i2c_answers_alone(m_handle); });
    return ok && alone != 0;
}

std::optional<IComponentModel::SpiInputPins> NativeDeviceProxy::spiInputPins() const {
    std::lock_guard<std::recursive_mutex> lock(m_deviceMutex);
    // Os slots de SPI só existem na vtable de um plugin de minor >= 1.
    if (!m_module || m_module->abiMinor() < 1 || m_health == PluginHealthStatus::Faulted) return std::nullopt;
    const LsdnDeviceVTable* vtable = m_module->deviceVTable();
    if (!vtable->spi_input || (!vtable->spi_clock_byte &&
        (m_module->abiMinor() < 2 || !vtable->spi_exchange_byte))) return std::nullopt;
    uint32_t clock = 0, data = 0;
    uint32_t supported = 0;
    const bool ok = CrashGuard::call(m_meta.typeId, [&] { supported = vtable->spi_input(m_handle, &clock, &data); });
    if (!ok) {
        m_health = PluginHealthStatus::Faulted;
        return std::nullopt;
    }
    const size_t pinCount = m_hostContext->declaredPins.size();
    if (!supported || clock >= pinCount || data >= pinCount || clock == data) return std::nullopt;
    return SpiInputPins{clock, data};
}

std::optional<uint32_t> NativeDeviceProxy::spiOutputPin() const {
    std::lock_guard<std::recursive_mutex> lock(m_deviceMutex);
    if (!m_module || m_module->abiMinor() < 2 || m_health == PluginHealthStatus::Faulted) return std::nullopt;
    const LsdnDeviceVTable* vtable = m_module->deviceVTable();
    if (!vtable->spi_output_pin || !vtable->spi_exchange_byte) return std::nullopt;
    uint32_t pin = 0, supported = 0;
    const bool ok = CrashGuard::call(m_meta.typeId, [&] { supported = vtable->spi_output_pin(m_handle, &pin); });
    if (!ok) { m_health = PluginHealthStatus::Faulted; return std::nullopt; }
    if (!supported || pin >= m_hostContext->declaredPins.size()) return std::nullopt;
    return pin;
}

std::vector<uint32_t> NativeDeviceProxy::spiOutputPins() const {
    std::lock_guard<std::recursive_mutex> lock(m_deviceMutex);
    if (!m_module || m_module->abiMinor() < 3 || m_health == PluginHealthStatus::Faulted) {
        const auto miso = spiOutputPin();
        return miso ? std::vector<uint32_t>{*miso} : std::vector<uint32_t>{};
    }
    const LsdnDeviceVTable* vtable = m_module->deviceVTable();
    if (!vtable->spi_output_pins) {
        const auto miso = spiOutputPin();
        return miso ? std::vector<uint32_t>{*miso} : std::vector<uint32_t>{};
    }
    std::vector<uint32_t> pins(m_hostContext->declaredPins.size());
    uint32_t count = 0;
    const bool ok = CrashGuard::call(m_meta.typeId, [&] {
        count = vtable->spi_output_pins(m_handle, pins.data(), static_cast<uint32_t>(pins.size()));
    });
    if (!ok) { m_health = PluginHealthStatus::Faulted; return {}; }
    if (count > pins.size()) return {};
    pins.resize(count);
    for (uint32_t pin : pins) if (pin >= m_hostContext->declaredPins.size()) return {};
    return pins;
}

bool NativeDeviceProxy::spiBytesMoveOutputs() const {
    // Antes da 4.3 o dispositivo não tinha como dizer quais saídas os bytes movem.
    return !m_module || m_module->abiMinor() < 3 || spiOutputPin() || !spiOutputPins().empty();
}

uint8_t NativeDeviceProxy::exchangeSpiByte(uint8_t byte) {
    std::lock_guard<std::recursive_mutex> lock(m_deviceMutex);
    if (!m_module || m_health == PluginHealthStatus::Faulted) return 0xFF;
    const LsdnDeviceVTable* vtable = m_module->deviceVTable();
    if (m_module->abiMinor() >= 2 && vtable->spi_exchange_byte) {
        uint8_t miso = 0xFF;
        uint32_t supported = 0;
        const bool ok = CrashGuard::call(m_meta.typeId, [&] { supported = vtable->spi_exchange_byte(m_handle, byte, &miso); });
        if (!ok) { m_health = PluginHealthStatus::Faulted; return 0xFF; }
        return supported ? miso : 0xFF;
    }
    if (m_module->abiMinor() >= 1 && vtable->spi_clock_byte) {
        const bool ok = CrashGuard::call(m_meta.typeId, [&] { vtable->spi_clock_byte(m_handle, byte); });
        if (!ok) m_health = PluginHealthStatus::Faulted;
    }
    return 0xFF;
}

void NativeDeviceProxy::writeSpiBytes(std::span<const uint8_t> bytes) {
    std::lock_guard<std::recursive_mutex> lock(m_deviceMutex);
    if (!m_module || m_health == PluginHealthStatus::Faulted) return;
    const LsdnDeviceVTable* vtable = m_module->deviceVTable();
    if (m_module->abiMinor() < 6 || !vtable->spi_write_block) {
        IComponentModel::writeSpiBytes(bytes);
        return;
    }
    const bool ok = CrashGuard::call(
        m_meta.typeId, [&] { vtable->spi_write_block(m_handle, bytes.data(), static_cast<uint32_t>(bytes.size())); });
    if (!ok) m_health = PluginHealthStatus::Faulted;
}

void NativeDeviceProxy::clockSpiByte(uint8_t byte) {
    std::lock_guard<std::recursive_mutex> lock(m_deviceMutex);
    if (!m_module || m_module->abiMinor() < 1 || m_health == PluginHealthStatus::Faulted) return;
    const LsdnDeviceVTable* vtable = m_module->deviceVTable();
    if (!vtable->spi_clock_byte) return;
    const bool ok = CrashGuard::call(m_meta.typeId, [&] { vtable->spi_clock_byte(m_handle, byte); });
    if (!ok) m_health = PluginHealthStatus::Faulted;
}

size_t NativeDeviceProxy::getState(uint8_t* out, size_t cap) const {
    std::lock_guard<std::recursive_mutex> lock(m_deviceMutex);
    size_t result = 0;
    const bool ok = CrashGuard::call(
        m_meta.typeId, [&] { result = m_module->deviceVTable()->get_state(m_handle, out, static_cast<uint32_t>(cap)); });
    if (!ok) {
        m_health = PluginHealthStatus::Faulted;
        return 0;
    }
    return result;
}

void NativeDeviceProxy::setState(const uint8_t* in, size_t len) {
    std::lock_guard<std::recursive_mutex> lock(m_deviceMutex);
    const bool ok = CrashGuard::call(
        m_meta.typeId, [&] { m_module->deviceVTable()->set_state(m_handle, in, static_cast<uint32_t>(len)); });
    if (!ok) m_health = PluginHealthStatus::Faulted;
}

std::vector<PropertyDescriptor> NativeDeviceProxy::propertyDescriptors() {
    std::lock_guard<std::recursive_mutex> lock(m_deviceMutex);
    if (m_propertyDescriptorsBuilt) return m_cachedPropertyDescriptors;

    std::vector<PropertyDescriptor> descriptors;
    descriptors.reserve(m_meta.propertySchema.size());

    for (const PropertySchema& schema : m_meta.propertySchema) {
        PropertySchema descriptorSchema = schema;
        descriptors.push_back(PropertyDescriptor{
            schema.id,
            schema.unit,
            [this, propertyId = schema.id, fallbackValue = schema.defaultValue] {
                std::lock_guard<std::recursive_mutex> lock(m_deviceMutex);
                const LsdnDeviceVTable* vt = m_module->deviceVTable();
                if (vt->get_property) {
                    LsdnPropertyValue abiValue{};
                    uint32_t found = 0;
                    const bool ok = CrashGuard::call(
                        m_meta.typeId, [&] { found = vt->get_property(m_handle, propertyId.c_str(), &abiValue); });
                    if (!ok) {
                        m_health = PluginHealthStatus::Faulted;
                        return fallbackValue;
                    }
                    if (found) return readAbiPropertyValue(abiValue);
                }
                const auto it = m_hostContext->properties.find(propertyId);
                if (it != m_hostContext->properties.end()) return it->second;
                return fallbackValue;
            },
            [this, propertyId = schema.id, affectsPinCount = (schema.flags & PropertySchemaAffectsPinCount) != 0](
                const PropertyValue& value) {
                std::lock_guard<std::recursive_mutex> lock(m_deviceMutex);
                m_hostContext->properties[propertyId] = value;
                const LsdnDeviceVTable* vt = m_module->deviceVTable();
                if (vt->set_property) {
                    LsdnPropertyValue abiValue{};
                    if (writeAbiPropertyValue(value, &abiValue)) {
                        const bool ok =
                            CrashGuard::call(m_meta.typeId, [&] { vt->set_property(m_handle, propertyId.c_str(), &abiValue); });
                        if (!ok) m_health = PluginHealthStatus::Faulted;
                    }
                }
                // `pinSpec` declarativo (manifesto, sem C nenhum) -- recomputa aqui, DEPOIS do
                // `set_property` acima (que pode ser um no-op pra um device puramente
                // pinSpec-driven, sem vtable de verdade fazendo nada com a propriedade). Um plugin
                // que em vez disso chama `pin_declare` na mão de dentro do próprio `set_property()`
                // já escreveu em `declaredPins` na chamada acima -- este bloco só roda de novo se
                // `pinSpec` também estiver presente (ver ComponentMeta::pinSpec: não deveriam
                // coexistir, mas não há necessidade de impedir).
                if (affectsPinCount && m_meta.pinSpec) {
                    m_hostContext->declaredPins = resolveDynamicPins(*m_meta.pinSpec, m_hostContext->properties);
                }
            },
            std::move(descriptorSchema),
        });
    }

    for (PropertyDescriptor& descriptor : descriptors) {
        if (descriptor.schema.id.empty()) {
            descriptor.schema.id = descriptor.name;
            const auto propertyIt = m_hostContext->properties.find(descriptor.name);
            if (propertyIt != m_hostContext->properties.end()) {
                descriptor.schema.valueKind = schemaKindFromValue(propertyIt->second);
                descriptor.schema.defaultValue = propertyIt->second;
            }
        }
    }

    m_cachedPropertyDescriptors = std::move(descriptors);
    m_propertyDescriptorsBuilt = true;
    return m_cachedPropertyDescriptors;
}

} // namespace lasecsimul::plugins
