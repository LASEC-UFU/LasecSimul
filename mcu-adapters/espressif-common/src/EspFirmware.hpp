/* O arquivo que o usuario escolheu pode rodar neste chip? Uma imagem de flash inteira: o bootloader no lugar de onde a
 * ROM o le, a tabela de particoes e o programa, com o tamanho de uma flash que o QEMU tem. Os enganos comuns sao o
 * arquivo do programa sozinho (firmware.bin), o .elf e o firmware compilado para outro chip da familia. Cada imagem
 * da Espressif comeca por 0xE9 e diz o chip nos bytes 12-13 (esp_image_header_t, ESP-IDF esp_app_format.h). */
#pragma once

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>

struct EspChipName {
    uint16_t imageId;
    const char* name;
    const char* esptool;
    uint32_t bootOffset; // de onde a ROM le o bootloader
};

constexpr EspChipName kEspChips[] = {
    {0, "ESP32", "esp32", 0x1000}, {2, "ESP32-S2", "esp32s2", 0x1000}, {5, "ESP32-C3", "esp32c3", 0},
    {9, "ESP32-S3", "esp32s3", 0}, {12, "ESP32-C2", "esp32c2", 0}, {13, "ESP32-C6", "esp32c6", 0},
    {16, "ESP32-H2", "esp32h2", 0}, {18, "ESP32-P4", "esp32p4", 0x2000},
};

/* A frase para o usuario, ou nada. `imageId`: o chip da placa. */
inline std::optional<std::string> espFirmwareProblem(const std::string& path, uint16_t imageId) {
    const EspChipName* board = nullptr;
    for (const EspChipName& chip : kEspChips)
        if (chip.imageId == imageId) board = &chip;
    if (!board) return std::nullopt;

    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    std::ifstream file(path, std::ios::binary);
    if (error || !file) return "não consegui ler o arquivo do firmware: " + path;

    const auto at = [&](uint64_t offset, size_t count) {
        std::string bytes(count, '\0');
        file.clear();
        file.seekg(static_cast<std::streamoff>(offset));
        file.read(bytes.data(), static_cast<std::streamsize>(count));
        bytes.resize(static_cast<size_t>(file.gcount()));
        return bytes;
    };
    const std::string merge = " Gere a imagem completa com: esptool --chip " + std::string(board->esptool) +
        " merge_bin --fill-flash-size 4MB -o merged.bin, com o bootloader, as partições e o programa.";
    if (at(0, 4) == std::string("\x7F" "ELF", 4))
        return "este é o arquivo .elf (os símbolos do programa); o simulador precisa da imagem da flash (.bin)." + merge;

    // O chip da imagem que comeca em `offset`, se ha' uma la'.
    const auto imageAt = [&](uint64_t offset) -> const EspChipName* {
        const std::string header = at(offset, 24);
        if (header.size() < 24 || static_cast<uint8_t>(header[0]) != 0xE9) return nullptr;
        const uint16_t id = static_cast<uint16_t>(static_cast<uint8_t>(header[12]) | (static_cast<uint8_t>(header[13]) << 8));
        for (const EspChipName& chip : kEspChips)
            if (chip.imageId == id) return &chip;
        return nullptr;
    };
    const EspChipName* found = imageAt(board->bootOffset);
    for (const uint32_t other : {0u, 0x1000u, 0x2000u})
        if (!found && other != board->bootOffset) {
            found = imageAt(other);
            if (found == board) return "o arquivo tem só o programa, sem o bootloader no começo da flash." + merge;
        }
    if (found && found != board)
        return "este firmware foi compilado para o " + std::string(found->name) + ", e a placa é um " + board->name +
               ". Compile o programa para o " + board->name + " ou troque a placa.";
    if (!found) return std::nullopt; // nada que se reconheca (flash cifrada, imagem propria): o chip decide

    // Com o bootloader no endereco 0, o programa sozinho tambem comeca por uma imagem: o primeiro segmento dele e' da
    // flash mapeada (0x3C000000 ou 0x42000000), o do bootloader e' da RAM.
    const std::string segment = at(board->bootOffset + 24, 4);
    if (segment.size() == 4) {
        const uint8_t region = static_cast<uint8_t>(segment[3]);
        if (region == 0x3C || region == 0x42) return "o arquivo tem só o programa, sem o bootloader no começo da flash." + merge;
    }
    constexpr uint64_t kMiB = 1024 * 1024;
    if (size != 2 * kMiB && size != 4 * kMiB && size != 8 * kMiB && size != 16 * kMiB) {
        char text[96];
        std::snprintf(text, sizeof(text), "a imagem tem %.2f MB; a flash precisa ter 2, 4, 8 ou 16 MB.", double(size) / double(kMiB));
        return text + merge;
    }
    return std::nullopt;
}
