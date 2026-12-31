#pragma once
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstring>

// RAM-backed flash boundary for the journal tests. The production storage
// code still selects, erases, writes, verifies, and reloads each sector.
constexpr uint32_t FLASH_SECTOR_SIZE = 4096;
constexpr uint32_t FLASH_PAGE_SIZE = 256;
constexpr uint32_t PICO_FLASH_SIZE_BYTES = 8 * FLASH_SECTOR_SIZE;
namespace JournalTest {
alignas(FLASH_SECTOR_SIZE) static uint8_t data[PICO_FLASH_SIZE_BYTES];
static size_t writeLimit = FLASH_PAGE_SIZE;
static unsigned erases = 0, programs = 0, lockouts = 0;
static bool parked = false;
static void reset() {
    std::memset(data, 0xff, sizeof(data));
    writeLimit = FLASH_PAGE_SIZE;
    erases = programs = lockouts = 0;
    parked = false;
}
}
#define XIP_BASE (reinterpret_cast<uintptr_t>(JournalTest::data))

static struct {
    void idleOtherCore() {
        assert(!JournalTest::parked);
        JournalTest::parked = true;
        ++JournalTest::lockouts;
    }
    void resumeOtherCore() {
        assert(JournalTest::parked);
        JournalTest::parked = false;
    }
} rp2040;

static void flash_range_erase(uint32_t offset, size_t size) {
    assert(JournalTest::parked && size == FLASH_SECTOR_SIZE && offset % FLASH_SECTOR_SIZE == 0);
    assert(offset >= 2 * FLASH_SECTOR_SIZE && offset < 6 * FLASH_SECTOR_SIZE);
    std::memset(JournalTest::data + offset, 0xff, size);
    ++JournalTest::erases;
}
static void flash_range_program(uint32_t offset, const uint8_t* bytes, size_t size) {
    assert(JournalTest::parked && size == FLASH_PAGE_SIZE && offset % FLASH_PAGE_SIZE == 0);
    assert(offset >= 2 * FLASH_SECTOR_SIZE && offset < 6 * FLASH_SECTOR_SIZE);
    for (size_t i = 0; i < std::min(size, JournalTest::writeLimit); ++i) {
        JournalTest::data[offset + i] &= bytes[i];
    }
    ++JournalTest::programs;
}
