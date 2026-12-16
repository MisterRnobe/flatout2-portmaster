# Stage 14.1 — what still loads from BFS

## Reproduce on macOS

Use matching game data, pack and production player. The first line printed by the
race runner gives the directory to use in the last command.

```sh
export SDL_AUDIODRIVER=dummy
python3 scripts/build_macos.py --production --host-only
python3 scripts/check_content.py work/production/fo2-content.bin
work/production/fo2 --metal-check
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
