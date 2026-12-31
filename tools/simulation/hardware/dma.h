#pragma once
#include <cstdint>

// Polling-only virtual board. No DMA channel is available.
struct dma_channel_config {};
enum dma_channel_transfer_size { DMA_SIZE_8, DMA_SIZE_16 };
inline int dma_claim_unused_channel(bool) { return -1; }
inline void dma_channel_unclaim(unsigned) {}
inline dma_channel_config dma_channel_get_default_config(unsigned) { return {}; }
inline void channel_config_set_transfer_data_size(dma_channel_config*, dma_channel_transfer_size) {}
inline void channel_config_set_read_increment(dma_channel_config*, bool) {}
inline void channel_config_set_write_increment(dma_channel_config*, bool) {}
inline void channel_config_set_dreq(dma_channel_config*, unsigned) {}
inline void dma_channel_configure(unsigned, const dma_channel_config*, volatile void*,
                                  const volatile void*, uint32_t, bool) {}
inline void dma_channel_set_write_addr(unsigned, volatile void*, bool) {}
inline void dma_channel_set_read_addr(unsigned, const volatile void*, bool) {}
inline void dma_channel_set_trans_count(unsigned, uint32_t, bool) {}
inline void dma_channel_start(unsigned) {}
inline bool dma_channel_is_busy(unsigned) { return false; }
inline void dma_channel_abort(unsigned) {}
