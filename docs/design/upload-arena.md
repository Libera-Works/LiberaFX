# The upload arena: particles written straight into GPU upload memory (#394)

**State (2026-12-26): not in the product.** A proof in Unreal draws the same picture, but it costs more processor time where the
driver puts mapped memory on the graphics card (§3). Its code is on the branch `perf/394-arena`. The next steps are in §4.

**Decision (user, 2026-12-26):** all effects share one arena of GPU memory. Every frame each draw gets one range of it, the game's
threads write the final values straight into the range, and draws find their particles by the offset. No particle goes through
ordinary memory on its way. Unreal comes first, as a proof in the engine; the other engines and renderers follow when it holds. **It did
not hold (§3).**

## 1. Why: the trial

Before this, the particles of a draw were read from the simulation, packed into an array, and the render thread copied the array
into mapped upload memory. A small program measured other ways on the simulation's real column layout and a real mapped upload heap
of Direct3D 12: 500,000 particles, 2 % holes, the shortest of 25 runs, on a shared PC (so the ratios count, not the times).
Nanoseconds per particle, **summed over the threads**, without the simulation step:

| Way | Bytes | 500 x 1,000, 1 thread | 500 x 1,000, 6 threads | 5 x 100,000, 1 thread | 5 x 100,000, 6 threads |
| --- | --- | --- | --- | --- | --- |
| Before: read, pack, bounds, then a copy | 80 | 24.9 | 38.3 | 23.1 | 36.2 |
| One pass over the columns, then a copy | 80 | 15.6 | 32.7 | 15.3 | 28.4 |
| One pass straight into upload memory | 80 | 9.5 | 15.4 | 9.4 | 14.1 |
| 12 columns into upload memory, after the step | 48 | 10.1 | 12.6 | 9.0 | 10.1 |
| 12 columns into upload memory, inside the step | 48 | 10.6 | 13.6 | 9.4 | 9.6 |
| 9 columns into upload memory, inside the step | 36 | 5.5 | 8.4 | 4.8 | 7.0 |
| 12 columns into ordinary memory, then a copy | 48 | 13.9 | 21.7 | 13.3 | 21.9 |

**These numbers hold for system memory only.** With 6 threads the 12 columns in upload memory save 65 to 70 % here, because the trial's
mapped memory was system memory. In the engine's process the same call gives memory on the graphics card on this PC, which takes less than
half as many bytes a second.

- With several threads the ordinary memory is the bottleneck. A faster pass alone gains little; leaving that memory out gains most.
- Writing inside the simulation step gains nothing clear. So the write stays after the last step: the live count is exact, and the
  blend between fixed steps stays where it is.
- The words and boxes of the one-pass way were the same bits as before. The trial has no custom values, blend, orientation or sort.

## 2. The proof in Unreal (code only on the branch `perf/394-arena`)

`FLiberaUploadRange` and `LiberaUploadArena` (`Gpu/LiberaGpuUploadArena.h`):

- **Pages** of 16 MB. A range larger than a page gets a page of its own size. The arena grows by pages; nothing is made again to grow.
- **A range** is given on the game thread while the shared effect world collects its draws: the counts are known then, so the ranges
  are exact and lie in the order of the draws. The threads then only write.
- **The life of a page:** mapped and ready → ranges hold it → the last range is gone → a GPU fence → ready again. So there is no fixed
  number of frames in flight, and an effect that keeps its last frame (a paused one) keeps its page. A page nobody used for 120
  frames is freed.
- **The GPU copies the ranges** of a draw or a batch into its particle buffer, neighbours in one copy. So the kernels did not change for
  the proof, and the GPU reads the upload memory once, as it did with the engine's own upload.
- **Write only.** Reading mapped memory is very slow. Core packs 64 particles at a time in the cache and copies them out in order
  (`CpuSpritePrepareDraw::writeOnly`); boxes and reach come from the simulation's values. Only tests read a range.
- **Fallback: ordinary memory and one copy**, as before. That is the way in the first frames, for less than 256 KB a frame (one small effect
  gains nothing), over the limit (`Libera.UploadArena.MaxMB`, 512), and on every graphics interface but Direct3D 12. A batch may mix both.

`Libera.GPU.UploadArena` checks the arena alone; `Libera.Runtime.DrawBatching` that the pictures are the same bits with and without it.

## 3. What the proof showed

500 effects with 1,000 particles each, 6 worker threads, shared PC, ms per frame, two runs each, alternating:

| | Ordinary memory, one copy | Arena |
| --- | --- | --- |
| Preparing, summed over the threads (traced) | 24.1 and 22.4 | 38.8 and 49.5 |
| Upload on the render thread's side (traced) | 4.3 and 4.2 | 0.3 and 0.3 |
| Processor time of all threads, with the empty scene | 88 and 76 | 92 and 91 |
| Game thread, median | 26.7 and 22.3 | 24.7 and 22.7 |
| GPU: the sprite passes with the copies | 2.2 and 2.5 | 3.2 and 3.4 |

With 30 workers: preparing 55 and 80 ms, all threads 177 and 195 ms (one run each).

**Why.** Speed of writing 16 MB of mapped memory in the engine's process (Radeon RX 6700 XT, one PC):

| Memory | 1 thread | 7 threads | Video memory grows |
| --- | --- | --- | --- |
| Upload heap, and the arena's pages | 11.4 GB/s | 11.3 GB/s | by 16 MB (measured for the heap) |
| System memory, write-combined | 11.4 GB/s | 11.3 GB/s | by 16 MB |
| System memory, cached | 56 GB/s | 131 GB/s (the data fit the caches) | no |

So the driver puts write-combined memory on the graphics card, and every byte crosses the bus while a thread waits. 40 MB take
3.5 ms. One thread that copies waits that long once; seven threads that write at once all wait. A small program gets system memory
from the same call (about 25 GB/s), so this cannot be known in advance.

The GPU's extra 1 ms is not examined. A likely reason: particles and custom values of a draw lie side by side, so neighbours are not
one copy, and the engine puts a barrier around each.

## 4. Next (decided 2026-12-26)

1. **Fewer bytes, ordinary memory, one copy (done).** One pass over the simulation's columns writes only the rows that the draw reads, dense:
   the layout is in `particle-layout.md` §3.6 (#225), and the kernels read it through that note's generated functions. This does not depend on the
   driver and serves all three engines. Evaluate and build stay two passes: joined they were tried and are slower on integrated graphics (below).
   Preparing on one thread, natively, on a PC that was in use (best frame, old and new program in turn): 200 effects with 1,000 particles
   25.6 → 16.5 ns for each particle; 500 effects with 1 particle about 600 → 62 ns for each effect, because the large buffers on the stack
   are gone. In Unreal the frame time is not measured yet: that needs a quiet machine.
2. **A small proof with cached system memory** that the GPU copies by itself: the threads write it at the speed of ordinary memory and
   no thread copies. The engine's interface has no such buffer, so it needs Direct3D 12 code of our own. It is taken only if it clearly
   beats step 1, measured in the engine's process.

Our kernels (render graph of a batch, then sprite instances) with 413,500 particles of the fountain, ms, best of 40, in a Direct3D 12 program
of its own on a PC that was in use (2026-12-26). Every variant wrote the same bits.

| | Radeon RX 6700 XT | Integrated graphics |
| --- | --- | --- |
| Elements of 80 bytes (before) | 0.968 | 15.19 |
| Rows with a layout word (step 1) | 0.935 | 14.37 |
| Step 1, both passes joined | 0.908 | 18.55 |
| Joined, registers held in the shader | 0.808 | 17.59 |

What each engine says about mapped memory:

| Engine | What its documentation or source says | Way |
| --- | --- | --- |
| Unreal, Direct3D 12 | A dynamic buffer stays mapped; a lock without overwriting returns the same memory. | as above |
| Unreal, Vulkan | A dynamic buffer is mapped memory too, but the lock without overwriting is not announced as supported. | fallback until tested |
| Unreal, Direct3D 11 | The engine's own per-frame read buffers are static there by default, to avoid stalls. | fallback |
| Unity 6000.3 | `GraphicsBuffer.LockBufferForWrite` returns GPU memory "if possible", else a temporary buffer; write only, in order; the caller avoids hazards. Nothing is said about other threads. | a ring of buffers, to be tested |
| Godot 4.8 | The extension interface has `buffer_update` with a byte array and no mapping. | the threads fill the array, then one copy |
