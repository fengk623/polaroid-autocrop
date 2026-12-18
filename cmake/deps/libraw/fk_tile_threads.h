/* FrameKeeper: threads for LibRaw's X-Trans demosaic where the compiler has no OpenMP runtime (Apple clang),
 * #124. Not part of LibRaw. The dependency build compiles a copy of src/demosaic/xtrans_demosaic.cpp whose
 * tile loop calls fk_libraw_for_tiles() in place of "#pragma omp parallel for schedule(dynamic)": the same
 * loop body, the tiles are independent of each other and each thread has its own buffer. */
#ifndef FK_TILE_THREADS_H
#define FK_TILE_THREADS_H

#ifdef __cplusplus
extern "C"
{
#endif
  /* Threads for the tile loop: 0 (the default) = one per core, at most 8 (a thread's buffer is 25 MB). */
  void fk_libraw_set_threads(int threads);
  /* The number in use, >= 1. */
  int fk_libraw_threads(void);
#ifdef __cplusplus
}

#include <atomic>
#include <thread>
#include <vector>

/* Calls body(top, thread) for top = first, first + step, ... < end, on up to `threads` threads (the calling
 * one included, thread = 0 .. threads - 1), each tile taken by the next free thread. `body` must not throw.
 * Returns when every tile is done. If the system refuses a thread, the others do its share. */
template <class Body> void fk_libraw_for_tiles(int first, int end, int step, int threads, Body body)
{
  const int n = (end - first + step - 1) / step; /* <= 0: nothing to do */
  std::atomic<int> next(0);
  auto work = [&](int thread) {
    for (int i = next.fetch_add(1); i < n; i = next.fetch_add(1))
      body(first + i * step, thread);
  };
  std::vector<std::thread> others;
  try
  {
    for (int t = 1; t < threads && t < n; t++)
      others.emplace_back(work, t);
  }
  catch (...)
  {
  }
  work(0);
  for (std::thread &t : others)
    t.join();
}
#endif
#endif
