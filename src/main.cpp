#include <sdk/os/debug.h>
#include <sdk/os/serial.h>
#include <cstdint>


extern "C" void SendMemoryRange(uint32_t startAddr, uint32_t endAddr);


int main() {

    /*Serial_Settings settings{};
    std::memset(&settings, 0, sizeof(settings));
    settings.bitrate = SERIAL_BITRATE_38400;
    settings.parity = SERIAL_PARITY_NONE;
    settings.data_length = SERIAL_DATA_LENGTH_8BIT;
    settings.stop_bits = SERIAL_STOP_BITS_1;*/
    /*uint8_t mode[] = {0,5,0,0,0,0};

    Serial_Open(reinterpret_cast<const Serial_Settings*>(&mode[0]));
    Serial_Write((unsigned char *)"Hallo", 5);
    Serial_Close(false);*/
    SendMemoryRange(0xFD800000, 0xFD800800);
    Debug_WaitKey();
    return 0;
}
