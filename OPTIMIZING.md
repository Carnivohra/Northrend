# Optimization Log

This document records performance experiments made to Northrend. Every entry keeps the benchmark conditions,
measured result, and final decision so unsuccessful or reverted approaches remain visible.

## Benchmark method

- Route: deterministic runtime benchmark route
- Duration: 90 seconds
- Comparison window: final 45 seconds after streaming and warm-up
- Primary metric: GPU and CPU frame time; FPS is supplemental
- Content: Northrend-Wotlk map configured by the benchmark client

Desktop:

- Build preset: `linux-benchmark`

Android:

- Build preset: `android-benchmark`
- Device ABI: ARM64
- Output: native timing data captured through Logcat
- Comparison order: indirect, direct, indirect

## WMO multi-draw indirect batching

Status: not retained

Baseline:

- GPU p50: 1.599 ms average, 1.080 ms minimum, 2.760 ms maximum
- CPU p50: 1.618 ms average, 1.089 ms minimum, 2.875 ms maximum
- FPS: 579.8 average, 312 minimum, 849 maximum
- WMO draws: 3,329 average calls and 1,752,875 average triangles
- WMO culling p50: 0.170 ms average
- Draw-batch rebuild p50: 0.210 ms average

Change:

- Store transformed WMO draws as indexed indirect commands.
- Group consecutive commands by compatible material state, mesh page, and index type.
- Submit each group with multi-draw indirect when supported, retaining a single-command fallback.

Result:

- GPU p50: 1.606 ms average, 1.063 ms minimum, 2.806 ms maximum
- CPU p50: 1.601 ms average, 1.067 ms minimum, 2.948 ms maximum
- FPS: 580.2 average, 297 minimum, 856 maximum
- WMO draws: 1,181 average calls, 3,310 average commands, and 1,758,436 average triangles
- WMO culling p50: 0.171 ms average
- Draw-batch rebuild p50: 0.217 ms average

Decision:

The number of WMO API calls fell by approximately 64.5%, but GPU frame time increased by 0.4% and the CPU and
FPS changes remained within measurement noise. The experiment did not improve the actual bottleneck, so the added
indirect-buffer complexity was removed while retaining this record.

Android validation:

The experiment was repeated on an ARM64 Android device using an indirect/direct/indirect sequence. The two indirect
runs produced nearly identical results, reducing the likelihood that cache state or run order caused the difference.

| Metric | Direct baseline | Indirect run 1 | Indirect run 2 | Indirect average |
| --- | ---: | ---: | ---: | ---: |
| GPU p50 | 20.432 ms | 28.528 ms | 28.121 ms | 28.325 ms |
| CPU p50 | 20.985 ms | 28.851 ms | 28.874 ms | 28.863 ms |
| FPS | 43.8 | 33.5 | 33.7 | 33.6 |
| Draw-batch rebuild p50 | 2.087 ms | 3.887 ms | 3.515 ms | 3.701 ms |
| Visible WMO sections | 9,508 | 9,692 | 9,733 | 9,713 |

The indirect path increased GPU frame time by approximately 38.6%, increased CPU frame time by approximately 37.5%,
and reduced FPS by approximately 23.3%. Visible WMO sections differed by only 2.2%, which is far too little to explain
the regression. Multi-draw indirect is therefore actively harmful on the tested Android driver, and the experiment
was not retained for ARM devices.

## Vulkan texture memory suballocation

Status: retained with 64 MiB blocks

Baseline:

- Android GPU p50: 20.432 ms average
- Android CPU p50: 20.985 ms average
- Android FPS: 43.8 average
- Each texture owned a separate `VkDeviceMemory` allocation.
- Streaming samples regularly spent hundreds of milliseconds per second in `vkAllocateMemory`.

Change:

- Allocate texture memory from reusable, memory-type-specific device-local blocks.
- Track aligned free ranges and merge adjacent ranges after texture destruction.
- Continue using dedicated allocations when required by the Vulkan driver.
- Expose used, committed, peak, block-allocation, and allocation-time counters to the benchmark logger.

Result on Android with 64 MiB blocks:

- GPU p50: 20.536 ms average
- CPU p50: 21.055 ms average
- FPS: 44.3 average
- Stable-window workload: 1,275 new images, 2 new blocks, and 40.332 ms in `vkAllocateMemory`
- Final memory: 3,447 MiB used and 5,376 MiB committed

Result on Linux with 64 MiB blocks:

- GPU p50: 1.205 ms average
- CPU p50: 1.207 ms average
- FPS: 709.4 average
- Final memory: 1,548 MiB used and 2,240 MiB committed

Rejected refinement:

A 16 MiB variant that immediately released empty blocks caused severe allocation churn on Android. Its stable window
created 346 blocks and spent 7,647 ms in `vkAllocateMemory`; FPS fell to 23.7 on average. That variant was reverted.

Decision:

The 64 MiB pool removes most Vulkan allocation calls without changing steady-state Android frame time. Its reserved
memory remains higher than its live usage, so future work should add heap-budget-aware trimming rather than freeing
every empty block during active streaming.

## Android WMO cost isolation

Status: diagnostic benchmark retained

Method:

- Add a benchmark-only build switch that suppresses WMO draw commands.
- Keep WMO loading, scene creation, visibility culling, and draw-batch preparation active.
- Compare the final 45 seconds of the same 90-second Android route with and without WMO draws.
- Use a full-frame A/B comparison because intermediate render-pass timestamps are deferred by the mobile tile-based
  renderer and cannot separate terrain from WMO reliably.

Result:

| Metric | WMO enabled | WMO disabled | Difference |
| --- | ---: | ---: | ---: |
| GPU p50 | 20.468 ms | 12.456 ms | -8.012 ms |
| CPU p50 | 20.980 ms | 13.901 ms | -7.079 ms |
| FPS | 44.5 | 65.0 | +20.5 |
| CPU WMO culling p50 | 1.808 ms | 2.307 ms | +0.499 ms |
| Draw-batch rebuild p50 | 1.931 ms | 1.647 ms | -0.284 ms |

The enabled run averaged 3,692 WMO draw calls, 2.17 million WMO triangles, and 1,281 WMO material bindings per
frame. WMO rendering therefore accounts for approximately 39% of the measured GPU frame time. The terrain and
remaining render work still require 12.456 ms without WMO, so reaching 120 FPS at the current resolution also
requires optimization outside the WMO pass.

## Generic render-cluster frame data

Status: retained as occlusion-culling foundation

Change:

- Represent imported WMO groups as renderer-independent clusters with local bounds and section ranges.
- Create world-space cluster instances without exposing WMO concepts to the renderer.
- Publish compact cluster-to-render-instance reference ranges through `RenderFrame`.
- Resolve references explicitly by ECS entity instead of depending on Flecs iteration order.

Android validation:

| Metric | Before clusters | Initial cluster frame | Difference |
| --- | ---: | ---: | ---: |
| GPU p50 | 20.468 ms | 20.624 ms | +0.156 ms |
| CPU p50 | 20.980 ms | 21.021 ms | +0.041 ms |
| Scene snapshot p50 | 0.369 ms | 0.410 ms | +0.041 ms |
| Draw-batch rebuild p50 | 1.931 ms | 1.931 ms | 0.000 ms |
| FPS | 44.5 | 44.0 | -0.5 |

The frame-time differences remain close to run-to-run noise, while the initial snapshot path exposed avoidable
temporary allocations during streaming. Membership and offset scratch vectors are now retained by `RenderScene`
and reused. A second comparable run was deferred because the USB-connected device continued heating while idle;
no unmeasured improvement is claimed here. The cluster data does not affect draw submission yet.

## Vulkan depth pyramid

Status: retained as an occlusion-culling prerequisite

Change:

- Preserve the frame depth buffer and expose it as a sampled image after the render pass.
- Build a half-resolution R32 depth pyramid for every swapchain image with conservative 2 x 2 minimum reduction.
- Keep the feature internal to Vulkan so renderer-independent frame and cluster data remain portable.
- Add a benchmark-only switch that skips pyramid dispatches while retaining otherwise identical render work.

Android validation:

| Metric | Pyramid enabled | Dispatch disabled | Difference |
| --- | ---: | ---: | ---: |
| GPU p50 | 21.242 ms | 20.258 ms | +0.984 ms |
| CPU p50 | 21.752 ms | 20.699 ms | +1.053 ms |
| FPS | 43.5 | 45.0 | -1.5 |
| WMO draw calls | 3,614 | 3,617 | -3 |
| WMO triangles | 1.93 million | 2.04 million | -0.11 million |
| Visible WMO sections | 8,796 | 9,053 | -257 |

The pyramid has a measurable cost before it rejects any work. The enabled run rendered slightly less WMO geometry,
so workload variance does not explain the regression. GPU occlusion culling must recover more than approximately
one millisecond on this device before the complete path can be considered a net optimization.

## Vulkan cluster visibility pass

Status: retained as a functional foundation; no performance gain claimed

Change:

- Test generic render-cluster bounds against the previous completed depth pyramid in a compute shader.
- Keep per-swapchain result buffers persistently mapped and consume them only after the existing image fence, without
  adding a GPU wait or synchronous readback.
- Reject stale results after camera or scene changes and require two consecutive occluded results before suppressing
  an instance.
- Upload cluster bounds to each swapchain slot only when the cluster revision changes.
- Add a benchmark-only switch that preserves the depth pyramid while disabling only cluster visibility dispatches.

Android validation:

| Metric | Visibility enabled | Visibility disabled | Difference |
| --- | ---: | ---: | ---: |
| GPU p50 | 20.139 ms | 20.458 ms | -0.319 ms |
| CPU p50 | 20.938 ms | 21.153 ms | -0.215 ms |
| FPS | 44 | 45 | -1 |

Both runs used the final 20 one-second samples of the same deterministic route with the device kept awake. The
opposing frame-time and FPS directions indicate normal run-to-run variance rather than a measurable improvement.
Depending on the camera position, 861 to 1,847 clusters reached the HZB test, but none was fully occluded. The current
aerial route therefore cannot amortize the depth-pyramid cost. A future ground-level or indoor benchmark is required
before enabling more aggressive culling or moving visibility consumption entirely into GPU-generated indirect draws.

## Global bindless material table

Status: rejected and reverted

Change tested:

- Replace the per-material descriptor sets with one update-after-bind texture table and one GPU material buffer.
- Keep the existing draw and instancing structure unchanged so only resource binding changes.
- Recycle texture and material slots only after the corresponding Vulkan submission has completed.
- Test both 16,384-entry and 4,096-entry texture tables on the Android benchmark route.

Android result:

| Variant | Typical stable GPU frame time | Typical FPS |
| --- | ---: | ---: |
| Per-material descriptors | approximately 20.5 ms | approximately 44 |
| Bindless, 16,384 entries | 150–180 ms | 5–7 |
| Bindless, 4,096 entries | 100–170 ms | 6–10 |

Reducing the table size did not remove the regression. The Adreno 720 driver supports Vulkan descriptor indexing,
but the global non-uniform combined-sampler access was drastically slower for this workload than compact
per-material descriptor sets. The complete bindless implementation was therefore removed. Future WMO optimization
should reduce draw submission and visible geometry without replacing the efficient mobile material binding path.


## Kalimdor desktop route, November 2026

Tests used an Intel Core i7-7700 and a Radeon RX 570 with RADV. The swapchain reported
1908 × 1031 during the comparison windows on the 1920 × 1080 desktop. The client used mailbox
presentation, a tile radius of 10 and the existing circular camera route on map 1. Terrain,
WMO rendering, blending, depth testing and cluster visibility were enabled.

Each run lasted 90 seconds. The tables use the final 45 one-second samples, after the initial
map load. FPS counts completed engine frames. GPU timing covers the graphics and visibility
passes. The full frame interval also includes simulation, streaming, CPU submission and waits.
Reported p50, p95 and p99 times are means of the corresponding one-second percentiles.

### Route measurements

| Profiled build | Mean FPS | FPS range per second | GPU p50 | CPU render p50 | Full frame interval p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Starting engine | 663.4 | 423–846 | 1.302 ms | 1.315 ms | unavailable |
| Shared WMO placements | 940.4 | — | 0.935 ms | — | unavailable |
| Final engine | 1,201.4 | 994–1,507 | 0.740 ms | 0.748 ms | 1.300 ms |

The final instrumented run improved throughput by 81.1% over the 663.4 FPS starting run.
A second starting run measured 631.4 FPS and GPU p50 of 1.298 ms while a build was active.
Final measurements ran without concurrent builds. Mean WMO triangles fell from approximately
1.75 million to 876,180 per profiled frame. The final terrain count was 750,199 triangles.
The final full frame interval p50 was 0.763 ms and p99 was 2.722 ms. The 0.833 ms budget
for 1,200 FPS was exceeded in some sections of the route.

| Release route without profiling | Mean FPS | Lowest second | Highest second | Seconds at or above 1,200 FPS |
| --- | ---: | ---: | ---: | ---: |
| Run 1 | 1,209.1 | 986 | 1,516 | 20/45 |
| Run 2 | 1,206.2 | 953 | 1,510 | 23/45 |

The measured release windows stayed at 1908 × 1031. The Linux release client also started with the interactive camera and
profiling disabled. The Android ARM64 native client linked with NDK r28c. Runtime measurements here cover Linux.

### Changes

- Track one resident WMO placement across all tiles that reference it. Its asset, transform,
  bounds and placement metadata distinguish conflicting IDs. The last tile releases the
  placement. A full Kalimdor scan found 1,881 placement records for 1,429 distinct IDs
  across 988 ADTs. One placement appeared in 16 tiles.
- Keep native 16-bit WMO indices with a per-section base vertex. Merge compatible opaque
  batches inside each visibility cluster. Preserve the order of blended batches. Share
  renderer material handles for identical texture sequences and material properties.
- Group terrain vertices by cluster and detail level for the GPU. Share ordinary terrain
  index lists on the CPU and keep custom lists for clusters with holes. For a hole-free
  tile, the shared lists save 444 KiB of index payload. Build cluster bounds and vertex
  material data on the loader. Only pending tiles enter the presentation preparation loop.
- Store GPU mesh sections in detail-level order and coalesce adjacent visible index ranges
  within a material. Reuse batch storage and record repeated WMO state changes once.
  Per-image presentation semaphores and submission serials track the lifetime of each
  swapchain image and avoid waits on recycled fences.

### Content checks

Across all 988 Kalimdor ADTs, 393 chunks contained hole masks. The reference comparison checked
224,566,020 indexed vertices at all three terrain detail levels, all alpha-map mip bytes,
texture-layer assignments and containment in the cluster bounds, using the terrain and alpha generation from engine commit
`56d02ba` and the original vertex material packing as the reference. The WMO check covered all
375 referenced models, 1,612 groups and 9,443,154 indices. It checked positions, normals, UVs,
cluster bounds, per-material index sequences and blended batch order. The 13,288 source batches
produced 11,948 sections. A separate resource-lifetime test covered duplicate references,
different material states, handle reuse and retry after an upload failure.

### Decisions from the comparisons

- WMO material sharing reduced material bindings from 1,187 to 626 per frame in the paired
  instrumented runs, at roughly 2,950 WMO draws and 0.87 million WMO triangles in both.
  The 375 models contained 4,150 material records and 1,344 distinct combinations of
  texture names, shader, flags and blend mode. Sharing primarily reduced descriptor use
  and state changes. The isolated FPS readings were 1,181 and 1,165.
- After an all-visible GPU result, the engine draws all instances and schedules the next probe
  after 64 ms. Any occluded result restores per-frame probing. Stale results are discarded on
  camera or scene changes. The time-based interval replaced a 16-submission interval. In that
  comparison GPU p95 fell from 0.921 to 0.848 ms and mean FPS rose from 1,165 to 1,204.
- Retained two frames in flight. A run with three frames in flight and periodic asset-cache
  cleanup averaged 1,187 FPS versus 1,181 before these changes, with the same GPU p50.
  Periodic cleanup was retained. The extra queued frame had no clear throughput benefit.
- Separate secondary command buffers for terrain and WMO draws measured 1,182 FPS. Discarding
  the depth attachment on frames without a probe measured 1,201 versus 1,204 FPS. Both
  experiments were removed. A tighter reverse-Z bias increased the cost of occlusion testing
  on this route and was also reverted.
- Checked another possible source of redundant WMO vertex work. Across 3,147,718 source
  triangles, none had two identical positions. Merging equal vertex attributes within groups
  would save only 767 of 4,378,663 simulated 32-entry post-transform cache misses. The
  authored vertex streams were retained.

### Reproducing the measurements

Run from the client checkout with the engine checkout beside it. The benchmark executable
reads the client data and configuration next to the executable. The links below use the
existing local WotLK client.

```sh
cmake --preset linux-benchmark -DFETCHCONTENT_SOURCE_DIR_NORTHREND="$PWD/../Northrend" \
  -DNORTHREND_BENCHMARK_DISABLE_WMO=OFF -DNORTHREND_BENCHMARK_DISABLE_HZB=OFF \
  -DNORTHREND_BENCHMARK_DISABLE_OCCLUSION=OFF
cmake --build --preset linux-benchmark -j4
for name in Data WTF; do
  test -e "build/linux/benchmark/$name" || ln -s "$PWD/client/$name" "build/linux/benchmark/$name"
done
timeout --kill-after=6s 90s stdbuf -oL ./build/linux/benchmark/Northrend-Wotlk > kalimdor.log 2>&1
awk '/^FPS: [0-9]+$/ {print $2}' kalimdor.log | tail -45 |
  awk '{s+=$1; hit+=($1>=1200); if(NR==1 || $1<lo)lo=$1; if($1>hi)hi=$1}
       END {if(NR)printf "mean %.1f FPS, range %d to %d, %d/%d seconds at 1200 FPS\n",s/NR,lo,hi,hit,NR}'
```

For the release-throughput measurement, add `-DNORTHREND_GPU_PROFILING=OFF` to the same
configure command, rebuild, and repeat the timed run. A time-limited run returns exit code
124. The normal playable release uses the `linux-release` preset with
`NORTHREND_BENCHMARK=OFF` and `NORTHREND_GPU_PROFILING=OFF`.

## Render-path simplification, November 21, 2026

The baseline was the working tree immediately before this refactor. The comparison used
the Kalimdor route and settings above on the i7-7700 and RX 570. Release runs alternated
in the order A, B, B, A. Each window measured 1908 × 1031 throughout the final 45 seconds
of a 90-second run. No builds ran during the sampling windows.

| Release build | Run 1 FPS | Run 2 FPS | Combined mean FPS | One-second range | Seconds at 1,200+ FPS |
| --- | ---: | ---: | ---: | ---: | ---: |
| Starting tree | 1,168.1 | 1,158.5 | 1,163.3 | 913–1,440 | 32/90 |
| Simplified tree | 1,168.4 | 1,171.3 | 1,169.9 | 920–1,457 | 35/90 |

The profiling builds ran twice each in A, B, B, A order with the same route and window size.
The batch mean weights each one-second mean by its sample count. Percentiles are means
of the reported one-second percentiles across both measurement windows. Draw batch
updates include rebuilding shared CPU lists and bringing an image’s GPU buffers up to date.

| Profiled metric | Starting tree | Simplified tree |
| --- | ---: | ---: |
| Draw batch update mean | 0.118 ms | 0.077 ms |
| Draw batch update p50 | 0.085 ms | 0.008 ms |
| Draw batch update p95 | 0.457 ms | 0.465 ms |
| GPU render p50 | 0.772 ms | 0.773 ms |
| CPU render p50 | 0.777 ms | 0.776 ms |
| Full frame interval p95 | 1.271 ms | 1.287 ms |
| Full frame interval p99 | 2.739 ms | 2.802 ms |

The release mean rose by 0.6%. Average CPU time per batch update fell by about 35%.
GPU p50 changed by 0.001 ms, while the full frame p95 rose by 0.016 ms. The new
release exceeded or equalled 1,200 FPS in 35 of 90 measured seconds.

The engine now prepares terrain ranges, visible instances and transforms once per relevant
scene change. Each swapchain image keeps its own GPU buffers and uploaded versions. Camera
and light share one uniform descriptor per image. Graphics pipeline variants reuse four shader
modules per swapchain, and the three compute passes share their pipeline creation code.

The asset streamer tracks the request and worker together by path. ADT, WDT, WMO, BLP and DBC
reuse bounds-checked little-endian reads. Mesh, texture and material IDs share the allocation
implementation and retain distinct handle types.

The engine's C++ source and headers decreased from 24,036 to 23,430 lines, including a reduction
from 8,997 to 8,568 under `Render/Vulkan`. The count excludes shader sources, generated code
and dependencies.

A synthetic three-image comparison checked draw order, material state, index ranges and
instance transforms across visibility changes, mesh changes, empty scenes and a batch reset.
It covered both index sizes, direct drawing and multi-draw indirect. A separate comparison
matched all camera and light values across 720 updates, two extents and nine Vulkan surface
transform flags. The four mesh shaders passed SPIR-V validation. Local checks also covered
truncated and unaligned asset reads, ID recycling, duplicate asset requests, priority promotion
requests, reload and cancellation during shutdown. The native Android arm64 client linked with NDK r28c.

## WMO draw ranges and shared terrain indices, November 21–22, 2026

The Core i7-7700 and Radeon RX 570 (RADV) ran the Kalimdor camera route at 1908 × 1031
with tile radius 10 and the existing LOD, terrain, WMO and occlusion settings. Each row below combines
two release runs from November 21. The order was A, B, B, A. Each 90-second run contributed its last
45 one-second FPS samples. A separate run that overlapped compilation was excluded.

| Release build | Run 1 mean | Run 2 mean | Combined mean | Lowest second | Highest second | Seconds ≥ 1,200 FPS |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Starting engine | 1,174.8 | 1,169.5 | 1,172.2 | 974 | 1,452 | 37/90 |
| Optimized engine | 1,242.8 | 1,235.6 | 1,239.2 | 946 | 1,537 | 54/90 |

Average throughput rose by 5.7%. The lowest one-second sample also fell by 28 FPS.
A further release comparison on November 22 after a system restart measured 1,176.3 and 1,233.8 FPS
for the starting and optimized builds respectively (+4.9%). Their one-second ranges
were 939–1,467 and 997–1,544 FPS. The optimized release reached 1,200 FPS in 26/45 seconds
on this run. The raw logs and the window sizes are in the client build directory under
`build/linux/release/geometry-release-{before,after}.{log,window}`.

- The WMO uploader packs sections by material within shared 16-bit base-vertex ranges. Visible opaque
  ranges with identical placement and render state can share a draw. Blended sections retain their
  order within each mesh batch.
- A regular terrain tile can reuse immutable indices on the same mesh page after a byte-for-byte
  comparison. Each reuse saves 454,656 bytes (444 KiB) of GPU index storage and upload. Of the
  988 Kalimdor tiles, 855 have the regular topology. Tiles with holes use their own indices.
- The draw batch reserves a transform range for each set of repeated instances. Visibility updates
  repack its visible prefix. Each swapchain image tracks its own pending writes. Coherent GPU-local
  memory can be written directly after the image fence signals. Other devices use staging.
- Terrain clusters test just the frustum planes intersecting their parent tile. In all-visible scenes
  the visibility pass advances the periodic probe deadline on submission to avoid redundant GPU work.

A reference comparison checked 375 WMO models, including 1,612 groups and 11,948 sections.
Their vertex attributes, cluster bounds and 9,443,154 effective indices matched the starting geometry.
A three-image regression compared draw traces for direct and staged writes, changing visibility,
missing meshes and image recreation. Further tests covered shared indices across pages, upload
failure and retry, and five memory-allocation and mapping cases. Frustum results matched the original
six-plane test in 524,288 cases. A second mesh test checked the uploaded bytes for 19,543 section
and LOD ranges across 1,024 meshes with 16-bit and 32-bit indices.

An experimental WMO frustum hierarchy added containment checks without improving the measured
culling time. The original WMO frustum path was retained.

The separate profiling builds ran on November 22 with the same extent and route. Each time percentile
is the mean of 45 one-second percentiles. The draw batch mean weights each interval by its sample count.

| Profiled metric | Starting engine | Optimized engine |
| --- | ---: | ---: |
| WMO draw calls per sampled frame | 2,952 | 1,521 |
| WMO triangles per sampled frame | 874,791 | 876,416 |
| Terrain triangles per sampled frame | 754,989 | 750,722 |
| GPU render p50 | 0.772 ms | 0.731 ms |
| CPU render p50 | 0.775 ms | 0.728 ms |
| Frame interval p95 | 1.307 ms | 1.196 ms |
| Frame interval p99 | 2.928 ms | 2.632 ms |
| Draw batch rebuild mean | 0.077 ms | 0.083 ms |
| Draw batch rebuild p95 | 0.492 ms | 0.507 ms |

The raw profiling logs and window-size samples are in the client build directory under
`build/linux/benchmark/geometry-profile-{before,after}.{log,window}`. The playable Android
arm64 APK passed signature verification. USB device enumeration returned no device for a mobile measurement.

## WMO vertex stride on Linux, November 27, 2026

The 24-byte WMO vertex drops the two terrain-only fields from the 32-byte layout. Both builds ran the
same camera route per map on the i7-7700 and RX 570 at 1908 × 1031. Each map used the order 32, 24, 24, 32
with profiling enabled and again with profiling disabled. Each run contributed its final 45 seconds out of 90.

| Map | Release FPS, 32 bytes | Release FPS, 24 bytes | Difference | GPU p50, 32 / 24 bytes |
| --- | ---: | ---: | ---: | ---: |
| Northrend | 603.0 | 603.6 | +0.10% | 1.494 / 1.492 ms |
| Kalimdor | 1249.3 | 1247.3 | −0.16% | 0.731 / 0.730 ms |

The desktop runs showed no repeatable FPS gain across maps. The vertex attributes, index sequences, section ranges
and cluster bounds matched across all 520 WMO models referenced on Northrend and all 375 on Kalimdor. Storing each
map's models once saved 48.2 MiB and 21.7 MiB of vertex payload respectively. Median process VRAM reported by the
driver was the same for both layouts on each route. The raw comparisons are in the client's `build/wmo-vertices` directory.
The engine retains the 32-byte layout.

## WMO preparation during streaming

The group-loading worker now packs WMO vertices, orders section indices and copies material descriptions before
publishing the shared asset. The presentation thread consumes it under the existing resource and upload budget.
For a manual comparison, run the previous 32-byte build and the updated profiling build on the same map and route.
Compare full-frame p95 and p99 during the initial load and tile transitions, alongside the WMO pending and visible
section counts. Use the warmed-up window separately for steady-state FPS.
