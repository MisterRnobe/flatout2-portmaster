# Stage 15.1 — original scene loops

## What the counters mean

The production player can run the original CPU material loop and still
render every resulting draw through native Metal. An empty indirect-call
inventory does not establish that the scene producer is independent of
the original engine. In particular, `attempted` in the old scene summary
starts **after** material selection. It also excludes entirely culled groups.

The audit is opt-in. Run with the matching macOS production build and
replace the directory below with the runner's first output line.

```sh
export SDL_AUDIODRIVER=dummy
python3 scripts/build_macos.py --production --host-only
python3 scripts/check_native_races.py --audit-loops --audit-graphics player \
    --case rocket --case stunt --case impact --case derby
python3 scripts/scene_loop_audit.py work/production/races-XXXXXXXX/*/session.log
```

* An **entry** is an invocation of one of four functions below. The hook in
  `runtime/guest/arm64_guest.h` skips the original body only after
  `fo2_scene_submitted()` succeeds. The opt-in observer in
  `runtime/guest/scene_capture.inc` classifies each entry as queued, culled
  or returned to the original body. An empty tree queue still reaches the
  original body, where a length check returns without drawing.
* A **range** is a separate call to `fo2QueueMaterialBatch` after the range
  and program have been resolved in `fo2_draw_range`. It can be accepted or
  declined. Ranges exclude direct scene packets, invalid inputs rejected
  before the call and other submission APIs. They do not measure GPU time.
  The material cleanup token tracks the enclosing 0x557060 queue slot
  across nested calls during auditing. Scope 20 is unresolved and 21 is
  outside that loop. A range outside it can still be guest-driven.
* The report uses complete windows of 120 scene boundaries with a primary
  race camera queue. It checks row totals against each window footer.
  Frontend, partial tails, other camera configurations and RT are outside
  this sample. The garage and startup movie need separate checks.
  `guest` keys are loop / slot / shader / family / blend / reason.
  4294967295 marks unreadable or absent material metadata.

## Static map

| Original entry | Function | What remains |
| --- | --- | --- |
| 0x4C9B80, 0x4C9DC0 | Camera and frame boundary | Observation only. The original code still controls the view and queue lifecycle. |
| 0x553CA0 | General sorter | Records the queue slot. Sorting and grouping still run, even for fully native groups. |
| 0x557060 | Sorted material group | Eight distinct call sites across multiple sorters. The hook recovers the slot from the first record when needed. |
| 0x555DC0 → 0x557140 | Sorted driver group | Two call sites. Ordinary drivers use native skinning. The direct driver classifier requires blend 0. |
| 0x555A60, 0x555B60 | Trunk and leaf loops | Called from 0x4CA5E8, 0x4CAF18 and 0x4CAFF8. Successful publication also consumes the queue and restores cached world state. |
| 0x5AB6E1, 0x5AD582, 0x5AD64E | Lower-level range submissions | Preserve indexed and non-indexed draw arguments. The consumer checks target, layout and state separately. |
| After 0x5AA3B2 | Postprocessing gate | Skips to 0x5AA71C only after native HDR claims the pass. See the separate POST counters. |

Call sites count unique original instruction addresses in the local lifted
sources. Several generated functions include copies of the same call.

## macOS production sample

34 complete windows, 4,080 camera frames. Counts in the last four columns
are per camera frame. Outside is a subset of ranges, with its share in
parentheses. Empty trees are a subset of original entries.

| Case | Frames | Queued entries (total) | Original entries | Empty trees | Ranges | Outside 0x557060 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Rocket | 1,200 | 75,865 | 61.51 | 0 | 230.38 | 157.67 (68.4%) |
| Stunt | 960 | 63,360 | 13 | 3 | 1,514.09 | 1,483.09 (98.0%) |
| Impact | 960 | 56,008 | 17 | 1 | 63.34 | 47.34 (74.7%) |
| Derby | 960 | 60,779 | 17 | 1 | 60.16 | 44.16 (73.4%) |

All measured ranges were accepted. No unresolved scopes or fully culled
entries appeared. The separate player inventory reported zero indirect
graphics dispatches. All reported POST windows bypassed the original pass.
These checks cover routing. They cannot establish image parity or speedup.

* Slot 4 (shader 15, family 0, blends 5 and 6) is the common residual
  material path. ShadowProjection and Modulate each contributed eight
  ranges per frame in Rocket, Impact and Derby, one each in Stunt.
  In Impact and Derby this accounts for every nonempty original entry.
* Rocket also has 40,093 ranges in slot 7, 18,444 in slot 8, 5,715 in
  slot 5 and 3,800 in slots 1 and 2 combined. Preserve dynamic program
  selection for lamps (35,991 Lamp and 1,668 Directional). Keep the
  translucent reset case in regression runs. Blend 2 reached the original
  driver loop 100 times, with 100 Driver ranges outside the material loop.
* Stunt has 24,000 slot 8 ranges (22,080 Window and 1,920 Glass) and
  3,840 slot 7 Lamp ranges. Outside the loop, Static2x, Diffuse and Texture
  alone contribute 779, 474 and 192 ranges per frame respectively.
  Program IDs in the range records are GroupProgram values, independent
  of the original shader IDs. They do not identify the calling object.

## Next migration

Start 15.2 by tracing the original callers of the three dominant outside
programs in Stunt at the range submission sites. Group by caller and
target before assigning ownership to a scene producer. For the first
bounded conversion, move both slot 4 variants together, preserving draw
order, target and state restoration. Compare captures and rerun all four
cases. Expect the corresponding original entries to disappear without
losing shadows. Keep the sorters until their queue and state side effects
are covered. Empty tree invocations alone do not justify a rendering change.
