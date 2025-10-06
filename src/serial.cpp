#include "sdk/os/debug.h"
#include "sdk/os/lcd.h"
#include <appdef.h>
#include <sdk/os/serial.h>

#include <cstdint>
#include <cstring>
#include <cinttypes>
#include <array>
#include <optional>
#include <algorithm>
#include <ranges>
#include <span>
#include <cstdio>

// ==========================================================
// Configuration
// ==========================================================
namespace SerialDump {

constexpr uint8_t STX  = 0x02;   // Start of packet
constexpr uint8_t EOT  = 0x04;   // End of transmission
constexpr uint8_t ACK  = 0x06;
constexpr uint8_t NACK = 0x15;

constexpr size_t PACKET_SIZE = 256 * 64;
constexpr int MAX_RETRIES = 5;

// ==========================================================
// CRC32 (IEEE 802.3 polynomial)
// ==========================================================
constexpr uint32_t crc32(const uint8_t* data, size_t len) noexcept {
    uint32_t crc = 0xFFFFFFFF;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int j = 0; j < 8; ++j)
            crc = (crc >> 1) ^ (0xEDB88320u & -(crc & 1u));
    }
    return ~crc;
}

// ==========================================================
// RAII Serial wrapper
// ==========================================================
class SerialPort {
public:
    SerialPort() = default;
    ~SerialPort() { close(); }

    bool open() {
        Serial_Settings settings{};
        std::memset(&settings, 0, sizeof(settings));
        settings.bitrate = SERIAL_BITRATE_115200;
        settings.parity = SERIAL_PARITY_NONE;
        settings.data_length = SERIAL_DATA_LENGTH_8BIT;
        settings.stop_bits = SERIAL_STOP_BITS_1;

        int res = Serial_Open(&settings);
        if (res == 0) {
            std::printf("Serial port opened.\n");
            return true;
        }
        std::printf("Serial open failed (%d)\n", res);
        return false;
    }

    void close() noexcept {
        Serial_Close(false);
    }

    void writeByte(uint8_t b) const noexcept { Serial_WriteSingle(b); }

    void writeBuf(std::span<const uint8_t> buf) const noexcept {
        size_t offset = 0;
        while (buf.size() - offset) {
            size_t free = Serial_PollTX();
            auto chunk = std::min(free, buf.size() - offset);
            if (!chunk) continue;
            Serial_Write(buf.data() + offset, chunk);
            offset += chunk;
        }
    }

    std::optional<uint8_t> readByte(int timeoutCycles = 150000) const noexcept {
        unsigned char ch;
        short count = 0;
        int retries = timeoutCycles;
        while (retries-- > 0) {
            if (Serial_PollRX() > 0) {
                if (Serial_Read(&ch, 1, &count) == 0 && count == 1)
                    return ch;
            }
        }
        return std::nullopt;
    }
};

// ==========================================================
// Packet sender (no dynamic memory)
// ==========================================================
class PacketSender {
public:
    explicit PacketSender(SerialPort& port) : serial(port) {}

    bool sendPacket(uint32_t index, const uint8_t* data, uint16_t len) const {
        std::array<uint8_t, 1 + 5 + PACKET_SIZE + 4> buf{}; // STX + header + data + CRC
        size_t pos = 0;

        buf[pos++] = STX;

        // Header (big endian)
        buf[pos++] = static_cast<uint8_t>((index >> 16) & 0xFF);
        buf[pos++] = static_cast<uint8_t>((index >> 8) & 0xFF);
        buf[pos++] = static_cast<uint8_t>(index & 0xFF);
        buf[pos++] = static_cast<uint8_t>((len >> 8) & 0xFF);
        buf[pos++] = static_cast<uint8_t>(len & 0xFF);

        // Data
        std::memcpy(&buf[pos], data, len);
        // CRC32 (big endian)
        uint32_t crc = crc32(&buf[pos], len);
        pos += len;

        buf[pos++] = static_cast<uint8_t>((crc >> 24) & 0xFF);
        buf[pos++] = static_cast<uint8_t>((crc >> 16) & 0xFF);
        buf[pos++] = static_cast<uint8_t>((crc >> 8) & 0xFF);
        buf[pos++] = static_cast<uint8_t>(crc & 0xFF);

        for (int attempt = 0; attempt < MAX_RETRIES; ++attempt) {
            serial.writeBuf({buf.data(), pos});
            auto resp = serial.readByte();
            if (!resp.has_value()) {
                std::printf("Timeout pkt %" PRIu32 "\n", index);
                continue;
            }

            if (*resp == ACK) {
                //std::printf("ACK pkt %u\n", index);
                return true;
            } else if (*resp == NACK) {
                std::printf("NACK pkt %" PRIu32 " (retry)\n", index);
            } else {
                std::printf("Unexpected %02X for pkt %" PRIu32 "\n", *resp, index);
            }
        }

        std::printf("Failed pkt %" PRIu32 "\n", index);
        return false;
    }

    void sendRange(uint32_t startAddr, uint32_t endAddr) const {
        if (startAddr >= endAddr) {
            std::printf("Invalid range.\n");
            return;
        }

        const uint8_t* mem = reinterpret_cast<const uint8_t*>(startAddr);
        size_t total = endAddr - startAddr;
        std::printf("Sending %u bytes...\n", static_cast<unsigned>(total));

        uint32_t index = 0;
        for (size_t offset = 0; offset < total; offset += PACKET_SIZE) {
            uint16_t chunk = static_cast<uint16_t>(
                std::min(PACKET_SIZE, total - offset)
            );

            if (!sendPacket(index++, mem + offset, chunk)) {
                std::printf("Aborted at pkt %" PRIu32 "\n", index);
                return;
            }

            //std::printf("Progress: %.1f%%\r",
            //            (100.0 * (offset + chunk)) / total);
            if ((index % 10)) continue;
            Debug_Printf(0, 20, false, 0, "%u", (unsigned)(offset + chunk));
            Debug_Printf(0, 21, false, 0, "%" PRIu32, index);
            LCD_Refresh();
        }

        serial.writeByte(EOT);
        std::printf("\nTransfer complete.\n");
    }

private:
    SerialPort& serial;
};

} // namespace SerialDump

// ==========================================================
// Entry point
// ==========================================================
extern "C" void SendMemoryRange(uint32_t startAddr, uint32_t endAddr) {
    using namespace SerialDump;

    SerialPort serial;
    if (!serial.open())
        return;

    PacketSender sender(serial);
    sender.sendRange(startAddr, endAddr);

    serial.close();
}
