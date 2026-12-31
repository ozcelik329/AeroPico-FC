#pragma once

#include "GpsTypes.h"

class GpsParser {
  public:
    enum class Frame : uint8_t { None, RejectedGga, NoFix, Fix };

    void reset();
    // True only for a checksum-verified satellite solution. frame() distinguishes
    // an explicit loss of solution from incomplete, foreign or corrupt data.
    bool push(char c, GpsFix& fix);
    Frame frame() const { return _frame; }
    uint32_t sentences() const { return _sentences; }
    uint32_t checksumErrors() const { return _checksumErrors; }

  private:
    static constexpr uint8_t MAX_SENTENCE = 96;
    Frame parseSentence(GpsFix& fix);

    char _buffer[MAX_SENTENCE] = {};
    uint8_t _index = 0;
    uint32_t _sentences = 0;
    uint32_t _checksumErrors = 0;
    bool _capturing = false;
    bool _sawCr = false;
    Frame _frame = Frame::None;
};
