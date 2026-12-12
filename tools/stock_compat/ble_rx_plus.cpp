// SPDX-License-Identifier: GPL-2.0-or-later
// Stock-only compatibility definitions copied/adapted from pinned upstream Mayhem sources.
// Linked into each PPMA only; not part of the stock firmware build.
#include "baseband_api.hpp"
#include "string_format.hpp"
#include "file.hpp"
#include "usb_serial_thread.hpp"
extern void stock_send_message(const Message*) asm("_ZN8basebandL12send_messageEPK7Message.lto_priv.0");

namespace baseband {
void set_btlerx(uint8_t channel_number) {
    const BTLERxConfigureMessage message{
        channel_number};
    stock_send_message(&message);
}
}

std::string to_string_mac_address(const uint8_t* macAddress, uint8_t length, bool noColon) {
    if (length == 0 || macAddress == nullptr) return "";
    std::string result;
    // Size = 2 chars per byte + 1 colon between bytes (if used)
    result.reserve((length * 2) + (noColon ? 0 : length - 1));
    constexpr char hex_chars[] = "0123456789ABCDEF";
    for (int i = 0; i < length; i++) {
        // Append the colon separator (if not the first byte)
        if (i > 0 && !noColon) {
            result += ':';
        }
        result += hex_chars[(macAddress[i] >> 4) & 0x0F];
        result += hex_chars[macAddress[i] & 0x0F];
    }
    return result;
}

uint64_t readUntil(File& file, char* result, std::size_t maxBufferSize, char delimiter) {
    std::size_t bytesRead = 0;
    if (maxBufferSize == 0) return 0;
    while (true) {
        char ch;
        File::Result<File::Size> readResult = file.read(&ch, 1);

        if (readResult.is_ok() && readResult.value() > 0) {
            if (ch == delimiter) {
                // Found the delimiter character, stop reading
                break;
            } else if (bytesRead < maxBufferSize - 1) {
                // Append the character to the result if there's space
                result[bytesRead++] = ch;
            } else {
                // Buffer is full, break to prevent overflow
                break;
            }
        } else {
            break;  // End of file or error
        }
    }

    // Null-terminate the result string
    result[bytesRead] = '\0';

    return bytesRead;
}

UsbSerialThread::~UsbSerialThread() {
    if (thread) {
        chThdTerminate(thread);
        chThdWait(thread);
        thread = nullptr;
    }
}
