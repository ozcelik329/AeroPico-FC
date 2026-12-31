// Replay the receiver's messages unchanged, then corrupt a single payload
// byte without touching the checksum. No positive fix is constructed here.
#include "drivers/gps/GpsParser.h"
#include <cassert>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <string>

static bool feed(GpsParser& parser, const std::string& sentence) {
    GpsFix fix{};
    bool accepted = false;
    for (char c : sentence) accepted |= parser.push(c, fix);
    return accepted;
}

int main(int argc, char** argv) {
    assert(argc == 2);
    std::ifstream input(argv[1]);
    assert(input);
    GpsParser parser;
    std::string line;
    uint64_t damaged = 0, truncated = 0, recovered = 0, records = 0;
    while (std::getline(input, line)) {
        assert(!line.empty());
        if (line.back() == '\r') line.pop_back();
        line += "\r\n";
        const auto end = line.find('*');
        assert(end != std::string::npos && line.front() == '$');
        assert(feed(parser, line));
        ++records;
        for (size_t i = 1; i < end; ++i) {
            const auto original = static_cast<uint8_t>(line[i]);
            for (unsigned v = 0; v <= 255; ++v) {
                if (v == original) continue;
                line[i] = static_cast<char>(v);
                assert(!feed(parser, line));
                ++damaged;
            }
            line[i] = static_cast<char>(original);
            assert(!feed(parser, line.substr(0, i)));
            ++truncated;
            assert(feed(parser, line));
            ++recovered;
        }
    }
    assert(records == 655 && truncated == recovered && damaged == truncated * 255);
    std::cout << "PASS records=" << records << " payload_mutations=" << damaged
              << " false_accepts=0 truncated=" << truncated
              << " resynchronized=" << recovered << '\n';
}
