import serial
import struct
import argparse
import binascii

# Simple protocol constants
HEADER_SIZE = 5          # packet index (uint24) + length (uint16)
CRC_SIZE = 4             # CRC32
ACK = b'\x06'            # ASCII ACK
NACK = b'\x15'           # ASCII NAK
END = b'\x04'            # ASCII EOT (end of transmission)

def recv_packet(ser):
    """Receive one packet and return (index, data) or None on error."""
    header = ser.read(HEADER_SIZE)
    if len(header) < HEADER_SIZE:
        return None, None

    # Big-endian (sender sends MSB first)
    index, length = struct.unpack('>IH', b"\x00" + header)
    data = ser.read(length)
    if len(data) < length:
        return None, None

    crc_bytes = ser.read(CRC_SIZE)
    if len(crc_bytes) < CRC_SIZE:
        return None, None

    crc_recv = struct.unpack('>I', crc_bytes)[0]
    crc_calc = binascii.crc32(data) & 0xFFFFFFFF

    if crc_recv != crc_calc:
        print(f"CRC mismatch on packet {index}: expected {crc_calc:08X}, got {crc_recv:08X}")
        return index, None

    return index, data

def main():
    parser = argparse.ArgumentParser(description="Receive memory dump over serial with integrity check (big-endian).")
    parser.add_argument("port", help="Serial port (e.g. COM3 or /dev/ttyUSB0)")
    parser.add_argument("baudrate", type=int, help="Baud rate (e.g. 115200)")
    parser.add_argument("outfile", help="Output file path")
    args = parser.parse_args()

    ser = serial.Serial(args.port, args.baudrate, timeout=2)
    print(f"Listening on {args.port} at {args.baudrate} baud...")

    packets = {}
    while True:
        marker = ser.read(1)
        if not marker:
            continue
        if marker == END:
            print("End of transmission.")
            break
        elif marker == b'\x02':  # Start of packet marker
            index, data = recv_packet(ser)
            if data is None:
                ser.write(NACK)
                print(f"NACK sent for packet {index}")
            else:
                ser.write(ACK)
                packets[index] = data
                print(f"Received packet {index}, {len(data)} bytes")
        else:
            # Unknown marker, skip
            continue

    ser.close()

    # Write packets to file in order
    with open(args.outfile, "wb") as f:
        for i in sorted(packets.keys()):
            f.write(packets[i])

    print(f"Dump written to {args.outfile}")

if __name__ == "__main__":
    main()