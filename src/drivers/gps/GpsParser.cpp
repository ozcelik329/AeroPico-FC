#include "GpsParser.h"

#include <string.h>

namespace {
int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

bool digit(char c) { return c >= '0' && c <= '9'; }

bool acceptedTalker(const char* p) {
    return !strncmp(p, "GP", 2) || !strncmp(p, "GN", 2) ||
           !strncmp(p, "GL", 2) || !strncmp(p, "GA", 2) ||
           !strncmp(p, "GB", 2) || !strncmp(p, "BD", 2) ||
           !strncmp(p, "GQ", 2) || !strncmp(p, "GI", 2);
}

// No truncation, implicit signs, exponent notation, NaNs or partial conversions.
// A maximum of nine integral digits keeps intermediate values within uint32_t.
bool digits(const char* p, size_t n, uint32_t& out) {
    if (!n || n > 9) return false;
    out = 0;
    for (size_t i = 0; i < n; ++i) {
        if (!digit(p[i])) return false;
        out = out * 10u + static_cast<uint32_t>(p[i] - '0');
    }
    return true;
}

bool decimal(const char* p, uint32_t& whole, uint32_t& fraction, uint32_t& scale) {
    const char* dot = strchr(p, '.');
    if (!digits(p, dot ? size_t(dot - p) : strlen(p), whole)) return false;
    fraction = 0;
    scale = 1;
    if (!dot) return true;
    const size_t n = strlen(dot + 1);
    if (!digits(dot + 1, n, fraction)) return false;
    for (size_t i = 0; i < n; ++i) scale *= 10u;
    return true;
}

bool utc(const char* text, uint32_t& utcMs) {
    const size_t length = strlen(text);
    if (length < 6 || (length != 6 && text[6] != '.')) return false;
    uint32_t time, fraction, scale;
    if (!decimal(text, time, fraction, scale)) return false;
    const uint32_t h = time / 10000u;
    const uint32_t m = time / 100u % 100u;
    const uint32_t s = time % 100u;
    if (h >= 24 || m >= 60 || s >= 60) return false;
    utcMs = ((h * 60u + m) * 60u + s) * 1000u + uint64_t(fraction) * 1000u / scale;
    return true;
}

bool coordinate(const char* text, const char* hemi, bool latitude, int32_t& e7) {
    const char positive = latitude ? 'N' : 'E';
    const char negative = latitude ? 'S' : 'W';
    if ((*hemi != positive && *hemi != negative) || hemi[1]) return false;
    const size_t width = latitude ? 4 : 5;
    if (strlen(text) < width || text[width] != '.') return false;
    uint32_t whole, fraction, scale;
    if (!decimal(text, whole, fraction, scale)) return false;
    const uint32_t degrees = whole / 100u;
    const uint32_t minutes = whole % 100u;
    const uint32_t maxDegrees = latitude ? 90 : 180;
    if (minutes >= 60 || degrees > maxDegrees ||
        (degrees == maxDegrees && (minutes != 0 || fraction != 0))) return false;
    // Preserve E7 precision even near ±180 degrees. Rounding the original
    // ddmm.mmmm through a float would lose metres before the division.
    const uint64_t num = (uint64_t(minutes) * scale + fraction) * 10000000u;
    const uint64_t den = uint64_t(60) * scale;
    e7 = int32_t(degrees * 10000000u + (num + den / 2u) / den);
    if (*hemi == negative) e7 = -e7;
    return true;
}

bool hdopValue(const char* text, uint16_t& result) {
    uint32_t value, fraction, scale;
    if (!decimal(text, value, fraction, scale) || value > 655) return false;
    const uint32_t scaled = value * 100u + (uint64_t(fraction) * 100u + scale / 2u) / scale;
    if (scaled >= UINT16_MAX) return false;
    result = uint16_t(scaled);
    return true;
}

bool metres(const char* text, float& result) {
    const bool negative = (*text == '-');
    if (negative || *text == '+') ++text;
    uint32_t value, fraction, scale;
    if (!decimal(text, value, fraction, scale)) return false;
    const uint32_t limit = negative ? 2000u : 100000u;
    if (value > limit || (value == limit && fraction)) return false;
    result = float(value) + float(fraction) / float(scale);
    if (negative) result = -result;
    return true;
}

bool decodeGga(char* payload, GpsFix& fix) {
    char* field[15] = {payload};
    size_t count = 1;
    for (char* p = payload; *p; ++p) {
        if (*p != ',') continue;
        if (count == 15) return false;
        *p = '\0';
        field[count++] = p + 1;
    }
    if (count != 15 || strlen(field[0]) != 5 ||
        !digit(field[6][0]) || field[6][1] || field[6][0] > '8') return false;
    fix.quality = uint8_t(field[6][0] - '0');
    const bool solution = gpsSatelliteSolution(fix.quality);
    fix.utcMs = UINT32_MAX;
    if (solution || *field[1]) {
        if (!utc(field[1], fix.utcMs)) return false;
    }
    fix.satellites = UINT8_MAX;
    if (solution || *field[7]) {
        uint32_t sats;
        if (strlen(field[7]) > 2 || !digits(field[7], strlen(field[7]), sats)) return false;
        fix.satellites = uint8_t(sats);
    }
    fix.hdopCm = UINT16_MAX;
    if ((solution || *field[8]) && !hdopValue(field[8], fix.hdopCm)) return false;

    // Quality 0, dead reckoning, manual entry and simulator reports cannot
    // establish a satellite solution, even if they contain coordinates.
    if (solution && (fix.satellites < 3 || fix.hdopCm == 0)) return false;
    if (solution || *field[2] || *field[3] || *field[4] || *field[5]) {
        if (!coordinate(field[2], field[3], true, fix.latitudeE7) ||
            !coordinate(field[4], field[5], false, fix.longitudeE7)) return false;
    }
    if (solution || *field[9]) {
        if (!metres(field[9], fix.altitudeM) || strcmp(field[10], "M")) return false;
    } else if (*field[10] && strcmp(field[10], "M")) return false;
    if (*field[11]) {
        float geoid;
        if (!metres(field[11], geoid) || strcmp(field[12], "M")) return false;
    } else if (*field[12] && strcmp(field[12], "M")) return false;
    if (*field[13]) {
        uint32_t age, fraction, scale;
        if (!decimal(field[13], age, fraction, scale)) return false;
    }
    if (strlen(field[14]) > 4) return false;
    for (const char* p = field[14]; *p; ++p) {
        if (!digit(*p) && !(*p >= 'A' && *p <= 'Z') && !(*p >= 'a' && *p <= 'z')) return false;
    }
    fix.valid = solution;
    if (!solution) {
        fix.latitudeE7 = fix.longitudeE7 = 0;
        fix.altitudeM = 0;
    }
    return true;
}
}  // namespace

void GpsParser::reset() {
    _index = 0;
    _capturing = false;
    _sawCr = false;
    _frame = Frame::None;
}

bool GpsParser::push(char c, GpsFix& fix) {
    _frame = Frame::None;
    if (c == '$') {
        reset();
        _capturing = true;
        return false;
    }
    if (!_capturing) return false;
    if (c == '\n') {
        _capturing = false;
        _buffer[_index] = '\0';
        _frame = parseSentence(fix);
        return _frame == Frame::Fix;
    }
    if (_sawCr || _index >= MAX_SENTENCE - 1) {
        reset();
    } else if (c == '\r') {
        _sawCr = true;
    } else if (c < ' ' || c > '~') {
        reset();
    } else {
        _buffer[_index++] = c;
    }
    return false;
}

GpsParser::Frame GpsParser::parseSentence(GpsFix& fix) {
    ++_sentences;
    char* star = strchr(_buffer, '*');
    if (!star || _buffer + _index - star != 3) {
        ++_checksumErrors;
        return Frame::None;
    }
    const int high = hexDigit(star[1]), low = hexDigit(star[2]);
    uint8_t checksum = 0;
    for (char* p = _buffer; p < star; ++p) checksum ^= uint8_t(*p);
    if (high < 0 || low < 0 || checksum != high * 16 + low) {
        ++_checksumErrors;
        return Frame::None;
    }
    *star = '\0';
    if (star - _buffer < 6 || !acceptedTalker(_buffer) || strncmp(_buffer + 2, "GGA,", 4))
        return Frame::None;
    GpsFix decoded{};
    if (!decodeGga(_buffer, decoded)) {
        fix = {};
        return Frame::RejectedGga;
    }
    fix = decoded;
    return fix.valid ? Frame::Fix : Frame::NoFix;
}
