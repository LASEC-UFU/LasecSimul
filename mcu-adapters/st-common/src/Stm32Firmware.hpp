/* O arquivo que o usuario escolheu pode rodar neste STM32? Aceita o .elf, o .bin da flash e o Intel HEX. Em todos, a
 * flash comeca pela tabela de vetores: o topo da pilha (numa RAM do chip) e o endereco do Reset_Handler (na flash, com o
 * bit 0 em 1, Thumb). Um arquivo de outro chip, sem a tabela, ou maior que a flash, e' recusado com a razao. */
#pragma once

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "Stm32Chip.hpp"

struct Stm32Memory {
    const char* chip;
    MemoryRange flash, sram, ccm;
};

enum class Stm32Image { Elf, Bin, Hex };

namespace stm32_firmware {

inline uint32_t word(const std::vector<uint8_t>& b, size_t at) {
    if (at + 4 > b.size()) return 0;
    return uint32_t(b[at]) | uint32_t(b[at + 1]) << 8 | uint32_t(b[at + 2]) << 16 | uint32_t(b[at + 3]) << 24;
}
inline uint16_t half(const std::vector<uint8_t>& b, size_t at) {
    return at + 2 > b.size() ? uint16_t(0) : static_cast<uint16_t>(b[at] | b[at + 1] << 8);
}

inline std::string hex(uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08X", value);
    return text;
}

inline std::optional<std::string> vectorProblem(const Stm32Memory& m, uint32_t stack, uint32_t reset) {
    const bool stackOk = (stack & 3u) == 0 && (m.sram.holds(stack) || m.ccm.holds(stack));
    const uint32_t entry = reset & ~1u;
    const bool resetOk = (reset & 1u) != 0 && (m.flash.holds(entry) || entry < m.flash.last - m.flash.first);
    if (stackOk && resetOk) return std::nullopt;
    return "a tabela de vetores no começo da flash não é de um " + std::string(m.chip) + " (pilha em " + hex(stack) +
           ", Reset_Handler em " + hex(reset) + "). Compile o programa para o " + m.chip +
           ", com o linker script dele (flash em " + hex(m.flash.first) + ").";
}

// O conteudo de um Intel HEX por endereco; vazio se uma linha estiver errada.
inline std::map<uint32_t, uint8_t> readHex(const std::vector<uint8_t>& text) {
    std::map<uint32_t, uint8_t> memory;
    const auto nibble = [](uint8_t c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
    };
    uint32_t base = 0;
    for (size_t i = 0; i < text.size();) {
        if (text[i] != ':') {
            ++i;
            continue;
        }
        std::vector<uint8_t> record;
        for (++i; i + 1 < text.size() && nibble(text[i]) >= 0 && nibble(text[i + 1]) >= 0; i += 2)
            record.push_back(static_cast<uint8_t>(nibble(text[i]) << 4 | nibble(text[i + 1])));
        uint8_t sum = 0;
        for (uint8_t byte : record) sum = static_cast<uint8_t>(sum + byte);
        if (record.size() < 5 || record.size() != record[0] + 5u || sum != 0) return {};
        const uint32_t address = uint32_t(record[1]) << 8 | record[2];
        if (record[3] == 0) {
            for (uint32_t k = 0; k < record[0]; ++k) memory[base + address + k] = record[4 + k];
        } else if (record[3] == 1) {
            break;
        } else if (record[3] == 2 && record[0] == 2) {
            base = (uint32_t(record[4]) << 8 | record[5]) << 4;
        } else if (record[3] == 4 && record[0] == 2) {
            base = (uint32_t(record[4]) << 8 | record[5]) << 16;
        }
    }
    return memory;
}

inline std::optional<std::string> elfProblem(const std::vector<uint8_t>& data, const Stm32Memory& m) {
    constexpr uint16_t kMachineArm = 40;
    if (data.size() < 52 || data[4] != 1 || data[5] != 1 || half(data, 18) != kMachineArm)
        return "este .elf não é de um processador ARM Cortex-M. Compile o programa para o " + std::string(m.chip) + ".";
    const uint32_t table = word(data, 28);
    const uint16_t entrySize = half(data, 42), entries = half(data, 44);
    for (uint16_t i = 0; i < entries; ++i) {
        const size_t at = size_t(table) + size_t(i) * entrySize;
        const uint32_t type = word(data, at), offset = word(data, at + 4), load = word(data, at + 12), bytes = word(data, at + 16);
        if (type != 1 || bytes < 8) continue; // PT_LOAD
        if (load == m.flash.first || load == 0) return vectorProblem(m, word(data, offset), word(data, offset + 4));
    }
    return "este .elf não tem nada no começo da flash (" + hex(m.flash.first) + "), onde o " + m.chip +
           " procura a tabela de vetores. Confira o linker script.";
}

inline std::optional<std::string> hexProblem(const std::vector<uint8_t>& data, const Stm32Memory& m) {
    const std::map<uint32_t, uint8_t> memory = readHex(data);
    if (memory.empty()) return "o arquivo .hex está vazio ou com uma linha corrompida.";
    std::vector<uint8_t> head(8);
    for (uint32_t k = 0; k < 8; ++k) {
        const auto found = memory.find(m.flash.first + k);
        if (found == memory.end())
            return "este .hex não tem nada no começo da flash (" + hex(m.flash.first) + "), onde o " + m.chip +
                   " procura a tabela de vetores.";
        head[k] = found->second;
    }
    return vectorProblem(m, word(head, 0), word(head, 4));
}

} // namespace stm32_firmware

inline Stm32Image stm32ImageKind(const std::string& path) {
    std::ifstream file(std::filesystem::u8path(path), std::ios::binary);
    char magic[4] = {};
    file.read(magic, 4);
    if (file.gcount() == 4 && magic[0] == 0x7F && magic[1] == 'E' && magic[2] == 'L' && magic[3] == 'F') return Stm32Image::Elf;
    return file.gcount() > 0 && magic[0] == ':' ? Stm32Image::Hex : Stm32Image::Bin;
}

/* A frase para o usuario, ou nada. */
inline std::optional<std::string> stm32FirmwareProblem(const std::string& path, const Stm32Memory& m) {
    using namespace stm32_firmware;
    std::error_code error;
    const auto size = std::filesystem::file_size(std::filesystem::u8path(path), error);
    std::ifstream file(std::filesystem::u8path(path), std::ios::binary);
    if (error || !file) return "não consegui ler o arquivo do firmware: " + path;
    constexpr uint64_t kTooBig = 256ull * 1024 * 1024; // um .elf com simbolos de depuracao cabe folgado
    if (size > kTooBig) return "o arquivo é grande demais para ser o firmware de um " + std::string(m.chip) + ".";
    std::vector<uint8_t> data(static_cast<size_t>(size));
    file.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));

    const Stm32Image kind = stm32ImageKind(path);
    if (kind == Stm32Image::Elf) return elfProblem(data, m);
    if (kind == Stm32Image::Hex) return hexProblem(data, m);
    if (data.size() < 8) return "o arquivo do firmware está vazio ou incompleto.";
    const uint32_t flashSize = m.flash.last - m.flash.first + 1;
    if (data.size() > flashSize) {
        char text[128];
        std::snprintf(text, sizeof(text), "o arquivo tem %.0f KB e a flash do %s tem %u KB.", double(data.size()) / 1024.0,
                      m.chip, flashSize / 1024u);
        return std::string(text);
    }
    return vectorProblem(m, word(data, 0), word(data, 4));
}
