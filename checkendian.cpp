#include <cstdint>
#include <iostream>

int main() {
    uint32_t x = 0x01020304;
    auto *p = reinterpret_cast<uint8_t*>(&x);

    if (p[0] == 0x04) std::cout << "little-endian\n";
    else if (p[0] == 0x01) std::cout << "big-endian\n";
    else std::cout << "unknown / mixed-endian\n";
}
