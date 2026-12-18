/* FrameKeeper: see fk_tile_threads.h. Not part of LibRaw. */
#include "fk_tile_threads.h"

#include <algorithm>

static std::atomic<int> fk_forced_threads(0);

void fk_libraw_set_threads(int threads) { fk_forced_threads.store(threads < 0 ? 0 : threads); }

int fk_libraw_threads(void)
{
  const int forced = fk_forced_threads.load();
  if (forced > 0)
    return forced;
  return std::max(1, std::min(8, static_cast<int>(std::thread::hardware_concurrency())));
}
