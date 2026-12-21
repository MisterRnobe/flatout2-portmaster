# Stage 14.1 — what still loads from BFS

## Reproduce on macOS

Use matching game data, pack and production player. The first line printed by the
race runner gives the directory to use in the last command.

```sh
export SDL_AUDIODRIVER=dummy
python3 scripts/build_macos.py --production --host-only
python3 scripts/check_content.py work/production/fo2-content.bin
work/production/fo2-diagnostics --metal-check
python3 scripts/check_native_races.py --trace-content --audit-graphics player \
    --case rocket --case stunt --case impact
python3 scripts/audit_content.py gamedata work/production/fo2-content.bin \
    work/production/races-XXXXXXXX/*/session.log
```

Omit the logs for inventory alone. Run the race suite separately with
`--verify-content` for comparisons. Verification can invoke the reference loader
on purpose (196 model compatibility reads in Impact here). Keep those logs out
of production measurements.

## Package inventory

This 259.70 MiB FAC1 pack passed validation for 26,614 payloads and 3,074
surface ranges. Counts reflect the local mounted archives and their overrides.
A path in the directory only establishes coverage. Device policy and integrity
checks can still select another route.

* 29 material programs and 21,804 RGBA mip records. RGBA accounts for 216.39 MiB
  (83% of the file). FTX1 covers 605 small texture paths.
* FTX2 covers 3,112 more paths using archive offsets. 2,907 entries still require
  zlib and 205 are stored directly. The cooker resolves DDS layout. On demand,
  the player reads the span, inflates as needed, checks its digest, skips the
  header and copies each mip. This Mac pack has no optional ASTC payloads.
  CPU texture locks still need access to the original blocks.
* Five of 3,722 DDS names are absent. All five are font atlases overridden by
  zoom_platform.bfs, larger than the 4,096-side block path limit. Some also
  exceed the cooker’s 32 MiB input cap. The 561 TGA names are outside this
  DDS count. Their presence alone says nothing about runtime use.
* 111 of 112 BGM paths are indexed, with 110 distinct mesh records, 254 vertex
  streams and 108 index streams. Inspect the different header of
  `data/global/overlay/overlayarrow.bgm` before extending the format.
  Runtime still constructs model instances, binds materials and owns mutable
  geometry for deformation.
* 48 FTG1 track records. Runtime still matches streams to game objects,
  selects static scenery and trees, and builds the shadow spatial index.

## One production run per case

Times are summed milliseconds from successful FTX2 loads across the entire
session including the frontend. Read includes allocation and archive access.
Inflate includes output allocation. Timings exclude GPU work, failed lookups
and the fallback decoder. Cache state and tracing affect results. These sums
cannot predict time to first video or steady-state FPS.

| Case | Requests / unique paths | Read | Inflate | SHA | Split | Model loads / compatibility reads | Native / eligible / total track surfaces |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Rocket | 187 / 163 | 76.1 | 142.4 | 33.7 | 6.2 | 18 / 0 | 2773 / 2773 / 3651 |
| Stunt | 161 / 145 | 39.4 | 55.6 | 16.3 | 2.1 | 3 / 0 | 786 / 786 / 2313 |
| Impact | 140 / 122 | 43.1 | 85.3 | 20.9 | 1.8 | 18 / 0 | 465 / 465 / 599 |

Each run missed the same five named paths before the intro. HUD numbers and
four TradeGothic atlases hit the native resize cache. Cache hits still hash
source data and the upload path decodes five 2048×2048 BC3 surfaces on CPU.
That produces 80 MiB of cumulative RGBA output. Three additional 1024×1024
BC1 decodes bring the total to 92 MiB per run. Peak residency and elapsed
decode time require separate measurements.

## Proposed next steps

1. **14.2 — Startup atlases.** Cook the existing resize operation into five
   2048×2048 BC3 surfaces (20 MiB before deduplication). Compare blocks against
   the current converter. Verify HUD text, alpha, device sizing and readback
   with warm and cold caches. Keep device format selection in the backend.
2. **14.3 — Selective texture storage.** Measure repeat loads and rank by
   inflate cost. Cars account for 63.3 ms in Rocket, tracks for 28.3 ms in
   Stunt. Storing all 2,497 distinct compressed DDS chains as GPU blocks alongside
   existing archives would add about 1.43 GiB before alignment and metadata.
   Compare a small hot set against a bounded cache before changing packaging.
3. **14.4 — Track preparation.** Profile track binding and spatial index
   construction. Move deterministic static data to the cooker and compare
   visibility sets while retaining dynamic objects and deformation at runtime.
4. **14.5 — Compatibility cleanup.** Investigate remaining misses and exercise
   overrides and unsupported formats before retiring redundant loader paths.
   Keep mobile performance validation pending until device testing resumes.

## Stage 14.2 — startup font atlases

The cooker now writes five FAT1 records. Each contains the tag, a little-endian
32-bit path length, the normalized path and one 2048×2048 BC3 level. The FAC1
directory stores the path key and payload checksum. Only oversized
non-power-of-two square DXT5 fonts get this treatment. The expanded BFS input
budget applies only to font DDS entries. The converter uses the same triangle
filter, encoder and floating-point contraction setting as the player.

Use the smallest available mip at least 2048 wide. For TradeGothic 16 this
means 2944 rather than 5888. The other four sources have one level. On the
Mac test data all five outputs matched the existing native resize cache
byte for byte. The pack grew from 272,312,404 to 293,284,688 bytes and now
indexes all 3,722 DDS names. The path count includes device-specific routes.

The BC route uploads blocks directly and retains the compressed shadow for
CPU access. A missing or corrupt record, an older pack or a backend requiring
RGBA or ASTC uses the existing loader. No new ASTC font variant is included.

```sh
export SDL_AUDIODRIVER=dummy
python3 scripts/check_native_races.py --cold-surfaces --verify-content --case rocket --case stunt
python3 scripts/check_native_races.py --disable-bc --verify-content --case stunt
```

With a fresh surface cache, Rocket and Stunt each logged five FAT1 uploads,
zero named texture misses and three remaining 1024×1024 BC1 software decodes.
Cumulative decoded output fell from 92 to 12 MiB. Peak memory and startup latency need separate measurements.
The Stunt run with BC disabled passed with zero FAT1 uploads.

## Stage 14.3 — common textures

Only 2–4 ms of inflate time per session came from repeated reads of the same
path in the 14.2 traces. A persistent RAM cache would miss the first load.
Instead, `config/hot_textures.txt` lists the 54 compressed FTX2 paths used in
all three cases. The cooker resolves overrides before selection, skips raw
archive entries and limits extra payloads to 20 MiB in list order.

Each HotDDS record contains the original inflated DDS including its 128-byte
header. Its key and checksum both match the FTX2 source SHA-256. Identical
files under different names share a record, including the Stunt and Forest
skid marks. The player reads on demand and uses the existing mip split,
upload, CPU shadow and optional ASTC routes. An absent or damaged record
falls back to the verified archive slice. Rebuild the pack after changing
the mounted game files.

The local pack grew by 17,184,200 bytes (16.39 MiB) to 310,468,888 bytes.
This trades more disk space and larger reads for less CPU work. GPU formats
and texture dimensions are unchanged. No persistent pixel cache is added.
Peak process memory and time to first video were not measured.

On this Mac, comparing the same 54 paths once each with warm filesystem
caches gave median times of 30.4 ms from BFS and 13.7 ms from FAC1. The
test alternated the order over 11 pairs of runs of readBlockPath with an
FTX2-only directory and the full pack. All mip bytes matched, including
when the packed reader had no access to the game archives. The benchmark
excludes GPU uploads. Cold storage and mobile results may differ.

To refresh the list, build a baseline pack with an empty list. Use the same
game data for every case and substitute the directory printed by the runner.

```sh
python3 scripts/prepare_content.py gamedata --output work/production/baseline.bin --hot-list /dev/null
SDL_AUDIODRIVER=dummy python3 scripts/check_native_races.py --trace-content --audit-graphics player \
    --content-pack work/production/baseline.bin --case rocket --case stunt --case impact
python3 scripts/audit_content.py gamedata work/production/baseline.bin \
    work/production/races-XXXXXXXX/*/session.log --write-common config/hot_textures.txt
```

Rebuild normally and trace again. The audit reports archive and packed
requests separately. The combined FTX2 time includes reading, validation,
any zlib decompression and splitting levels across the whole session.

| macOS case | BFS requests before → after | Packed requests | Total FTX2 ms before → after |
| --- | ---: | ---: | ---: |
| Rocket | 187 → 109 | 78 | 292 → 239 |
| Stunt | 161 → 90 | 71 | 150 → 98 |
| Impact | 140 → 68 | 72 | 201 → 164 |

These are single production sessions with identical request counts per
case. Background work and filesystem caching can change timings for the
remaining archive reads. Use the paired measurement above to isolate the
effect on the selected set.

## Stage 14.4 — spatial ordering and ground height

FTG1 already contains static surface membership, draw ranges and local
bounds. A companion FSP1 record under the same surface count, static count
and anchor stores two arrays of little-endian 16-bit W32 row IDs. Both
cover every indexed draw and omit billboard points. The first array is
spatially partitioned along the widest axis down to runs of eight or fewer.
The second is sorted by the lower Y coordinate for fog placement.

At load time the game still selects the active material and tree subset.
The player filters both arrays against that subset, selects the same
quarter-height sample and refits node bounds from the leaves upwards.
This avoids repeated median partitions. Node bounds depend on the live
subset, so the player cannot safely reuse unfiltered leaf offsets. Shadow
submission retains source order. Cars, moving props and deformation stay
on their existing paths. Missing tables, incomplete bindings, inconsistent
orders or transformed geometry use the previous runtime builder.

The 48 tables added 469,084 bytes including alignment and directory entries.
The temporary ID maps are released after track setup. The runtime still
retains a shadow tree. No reduction in resident memory was established.

The [independent W32 comparison](scene-preview.md) covered 116,036 indexed
draws and excluded 342 billboard rows across all 48 tracks. For 16 camera
positions per track it checked the ordered caster IDs and both cascade masks
against the previous tree, and checked ground height against sorted bounds.
All 768 views agreed. The live comparison also checks every culled surface
against the two projections when running with `--verify-content`.

```sh
SDL_AUDIODRIVER=dummy python3 scripts/check_native_races.py --verify-content \
    --case rocket --case stunt --case impact
```

Look for `[FO2 TRACK INDEX] spatial=1`. Here `restore_us` includes the FAC1
read, validation, filtering and refit. In verification mode `build_us`
times the reference tree and ground calculation on the same live entries.
These single samples measure setup once per track. The separate `bind_us`
includes geometry comparison work in verification mode.

| Case | Active surfaces | Reference build, µs | FSP1 restore, µs |
| --- | ---: | ---: | ---: |
| Rocket | 2,773 | 411 | 86 |
| Stunt | 786 | 111 | 53 |
| Impact | 465 | 134 | 54 |

## Stage 14.5 — isolate the model comparison reader

The direct constructor receives a model path and reads FMD1 tables from
FAC1. The original constructor reads a logical BGM file through a 16 KiB
window. Before this change, generic archive reads, seeks and closes still
consulted the model comparison reader even in the direct player. Those
callbacks could acquire the guest machine lock, look up an open model or
check a file's sizes against the model directory.

The macOS production build now substitutes three objects together. The
direct guest runtime excludes `model_reference.inc`, the generic file
reader in `recomp_0021.c` omits the callbacks and `recomp_0023.c` still
uses the FAC1-only constructor. The iOS CMake targets set the same
`FO2_DIRECT_MODELS` definition for both guest and host. The game still
drains outstanding I/O before constructing resources. Ordinary BFS reads
and the guest ABI remain available.

The diagnostic macOS build, offline effects tool and `fo2-model-reference`
retain the comparison path. The shared content pack retains the model
reconstruction metadata (836,880 payload bytes here) used by the independent
validator and reference player. The production loader does not read it.
The asset audit distinguishes `native_model_paths` from
`reference_only_models`. Rebuild FAC1 after changing the mounted archives.

### Coverage and retained paths

* The local pack has 111 named models with FMD1 tables and zero paths with
  only a reference record. The independent model checker compared all 111
  against reconstructed models. `data/global/overlay/overlayarrow.bgm` has
  version 0x10004. The cooker expects 0x20000. It remains unindexed.
  Neither the executable nor the other 2,699 scanned non-media archive
  entries up to 32 MiB contained the literal name. A dynamically composed
  path remains possible. An unsupported model reaching the direct
  constructor still reports a model error.
* Keep the texture fallback for RGBA devices, absent ASTC variants,
  unsupported formats and damaged records. BC-disabled runs exercise it.
  The three additional startup BC1 conversions also use the surface cache.
* Keep verified BFS slices for texture chains outside the common set, and
  for recovery when an optional HotDDS payload fails validation.
* Keep runtime track binding and the shadow index builder for older packs,
  changed streams and incomplete live surface sets. The comparison mode
  also needs the original calculations.

Use `python3 scripts/check_renderer_dependencies.py` on the unstripped
macOS player. It requires the direct constructor and rejects the seven
reference callbacks. For live comparisons use `--verify-content` with
Rocket, Stunt and Impact. This selects the reference binary only for
Impact. Repeat Impact with `--audit-graphics player --trace-content` to
exercise the same scene in the production binary.

On macOS, the release check passed for the player and rejected the reference
binary as expected. Rocket, Stunt and Impact opened 18, 3 and 18 models
respectively with zero comparison reads. In the separate reference run,
Impact opened 18 models and logged 196 comparison reads. All four runs
passed. These checks cover path selection and correctness. They do not
establish an FPS or load-time gain.
