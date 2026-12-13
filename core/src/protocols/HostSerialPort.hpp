#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace lasecsimul::protocols {

/** Prefix of the hidden end of a virtual serial port pair the LasecSimul
 * creates (Windows: the bundled com0com driver; elsewhere: VirtualSerialPort.hpp):
 * the other program opens COM3, the simulation opens LSIM_COM3. Same convention
 * in extension/src/serialport/virtualPorts.ts and the Serial Port plugin. */
inline constexpr const char* kVirtualPortPrivatePrefix = "LSIM_";

inline std::string virtualPortPrivateName(const std::string& name) { return kVirtualPortPrivatePrefix + name; }

/** A host serial port (COMx / /dev/tty*) in non-blocking mode: `read`
 * returns what has arrived, `write` queues bytes in the driver. Used by the
 * HART modem, whose PC side is a real or virtual serial port. A name with a
 * LasecSimul virtual pair opens the pair's hidden end. */
class HostSerialPort {
public:
    enum class Parity : uint8_t { None, Even, Odd };

    HostSerialPort() = default;
    HostSerialPort(const HostSerialPort&) = delete;
    HostSerialPort& operator=(const HostSerialPort&) = delete;
    ~HostSerialPort() { close(); }

    bool open(const std::string& name, uint32_t baud, uint8_t dataBits, Parity parity, uint8_t stopBits);
    void close();
    bool isOpen() const noexcept { return m_open; }
    /** Bytes available now (never blocks); 0 when none or on error. */
    size_t read(uint8_t* out, size_t capacity);
    /** Bytes accepted by the driver. */
    size_t write(std::span<const uint8_t> bytes);
    const std::string& error() const noexcept { return m_error; }

private:
    void fail(const std::string& message, unsigned long code);
    bool m_open = false;
    std::string m_error;
#if defined(_WIN32)
    void* m_handle = nullptr;
#else
    int m_fd = -1;
#endif
};

} // namespace lasecsimul::protocols
