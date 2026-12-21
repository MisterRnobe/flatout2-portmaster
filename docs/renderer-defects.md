# Renderer defect backlog

Open review items from the Carbon review of 8c2da13..5dfb5d6. These are
hypotheses until reproduced. Track fixes separately from the 16.2 extraction.

| ID | Status and risk | Reproduction and acceptance |
| --- | --- | --- |
| R1 | [22.2](#222--upload-ownership-and-shutdown) fixed guest spans on failed publication, retained shadows and decoder shutdown. No retained queued payload reproduced. | Run the memory check with and without decode workers and asynchronous locks. Keep the independent MetalFX observation separate. |
| R2 | [22.3](#223--descriptor-reuse) fixed a forced collision after 2²⁰ publications. No spontaneous stale call observed. | Recycle a state block through all generations at one address. Check the stale descriptor before indirect dispatch and release the exhausted slot at shutdown. |
| R3 | Guarded in [20.4.4](architecture-20.md#2044--packed-group-preflight-and-viewport-checks). The old preparation could accept a handle of the wrong kind or an unsupported projection. No spontaneous failure observed. | Packed groups check bindings, uploads and pending transforms before traversal. Keep the queue guards and the no-replay rule for late failures. |
| R4 | Not reproduced in [20.4.4](architecture-20.md#2044--packed-group-preflight-and-viewport-checks). Both entry paths agree. | Keep the Metal fixture comparing producer reads and actual viewport after recording, target reset, capture, apply and block retirement. |
| R5 | Confirmed and fixed in [22.1](#221--plain-surface-unlock-ordering). Guest unlock raced a queued pixel read. | Keep direct mappings on the FIFO. Check mapped rejection, shadow visibility and committed pixels in both lock modes. |

## Stage 20.2.2 checks

* R1. Confirmed and fixed a separate command ring leak at stop. Join the
  worker before deleting the ring. Keep upload payloads owned during
  packet construction and defer decode submission until after barriers.
  Invalid raw and decoded writes released their targets. The small FIFO
  restarted and stopped twice. No full-process leak sanitizer run.
* R2. The CPU fixture recycled a state block at the same guest address
  after a forced serial gap of 2^20. The wire token matched as expected.
  Retirement cleared the lookup and the new object's full serial differed.
  A surface shadow with the same address and a 2^20 serial gap was discarded.
  The token alone cannot identify a retained resource. No spontaneous
  stale guest call has been established. Pass snapshots own image views.
* R5. The FIFO mapping fixture passed targeted ASan and TSan checks with
  both settings of FO2_ASYNC_SURFACE_LOCKS. It checks ordered mapped
  access, rejection, readback and release. The fixture bypasses guest
  lock selection. The plain surface shortcut was subsequently tested in 22.1.

## R6 — intermittent HDR handoff in Impact

Observed both before and during 16.3. In a 1,024-slot FIFO run the log
reported "Native HDR did not start" followed by "Native HDR resumed".
Frame 1054 reported 13 dropped post candidates across 8 signatures.
Frame marker 1055 recorded 12 deferred calls. The packed groups reported
no declines in the sort audit. A prior Impact capture from December 16
at 17:09 also recorded 13 post candidates with the same handoff.
The final small-FIFO rerun passed. The root cause remains open.

Reproduce with repeated Impact runs using --small-fifo --audit-loops
--audit-graphics player. Correlate PostGate::scheduled, bypassed and
seeded with the color target, lighting validity, camera and the first
successful scene seed in scene_live.inc. Verify every bypassed frame has
a native seed and no guest post is restored during the race. Keep the
strict draw, native post and graphics dispatch checks enabled.

### 21.6 — Frame visibility during HDR handoff

The host polls visibility independently. Previously the producer could
bypass guest post while the renderer saw the race as inactive during
the first full-size lit draw. A temporary macOS build forced the mesh
renderer to see an inactive race for one frame (1054) on a 1,024-entry
FIFO. This reproduced a claim without a seed, guest post restoration,
13 strict post drops across eight signatures and subsequent recovery.
The archived incident has no visibility trace to prove that trigger.

The first mesh now snapshots race visibility for its arena. All queued
meshes, HDR initialization, masks, atmosphere and the decision to bypass
guest post share that value. Synchronous previews keep their local check.
The existing Present fence protects retirement and the fallback remains
available after a real seed failure.

With loop audits enabled, `[FO2 HDR FRAME]` records the first candidate
and seed indices (one-based), lighting, color attachment and camera
after retirement. Impact checks the individual claims and seeds including
the partial final window and reconciles the complete 120-frame windows.

Repeating the forced change produced a seed on mesh 1 at frame 1054.
The diagnostic run passed all 1,078 traced frames. Four production runs
(default and short FIFO, with and without pause) seeded all 4,306 claimed
frames with no restoration or strict drops. The fault injection was
confined to a separate local build.

## R7 — Impact projection input count

The stage 16.4 Impact pause run had 7,619 and 7,655 projection inputs
over 960 camera frames. Both program counts matched their inputs and
the native route count was 15,274. The audit requires at least 7,680
inputs per program. An earlier small-FIFO run also fell short with 7,607
and 7,661. The final small-FIFO run passed with 7,680 each.

The second parallel 19.2.1 test matched all 7,622 and 7,680 inputs
(15,302 outputs). The first run had 7,680 of each over 960 views.

The parallel 19.7 run received 7,603 and 7,633 inputs over 960 views.
All 15,236 reached the native projection path and matched the outputs.

Keep both input coverage and exact output checks. Trace scope 4 by vehicle
and frame before culling and at submission, including pause and respawn.
Determine whether fewer vehicles legitimately contribute or the producer
misses a projection before the audited groups. The cause remains open.

Stage 18.3 reproduced this on Impact without pause. The intermediate
mirror run received 7,614 and 7,642 inputs in 960 frames. Both outputs
matched and the native route total was 15,256. The subsequent production
run passed the same checks over 1,080 frames.

Stage 18.7 localized a shortfall to the projector geometry before slot 4.
Impact registered 8,640 projector visits in 960 views. The two embedded
parts had 998 and 1,031 zero vertex counts, respectively, versus 960 each
in the passing 18.6 run. All 109 additional empty parts occurred in views
721–840. The reconstructed and original slot 4 both contained 15,251
records. Scope 4 received and emitted 7,609 and 7,642 records by program.
The sorter lost no inputs. Trace the writes of the 16-bit vertex counts
at projector+0x58 and +0x8c to determine when empty geometry is expected.
Keep the existing baseline until that condition is understood.

In the first 20.4.2 small-FIFO parallel run, Impact supplied 7,634
ShadowProjection and 7,605 Modulate inputs over 960 views. Both totals
matched their submitted ranges, with 15,239 native groups in slot 4.
The camera threshold of 7,680 per program failed. Separately, both
traversals of buckets 6 and 19 matched all 8,426 expected pairs in
completed Present windows. The first repeat also fell short, with 7,679
and 7,610 matching inputs and outputs. The next two runs, with 1,024
and default queue sizes, each passed with 7,680 per program. The cause
remains open and the thresholds are unchanged.

In 20.4.3 the first parallel Impact run had 7,663 and 7,602 inputs in
960 camera views. The two submitted totals matched exactly. The repeat
passed at 7,680 each. No threshold change.

In 20.5.4 parallel Impact with SSR and a 1,024-entry FIFO produced
7,644 and 7,612 inputs over 960 views. Submissions matched both totals
and all 15,256 native groups. The isolated repeat passed with 8,640
per program over 1,080 views. The threshold remains eight per view.

In the first 21.2 matrix, Impact had 7,680 ShadowProjection and 7,622
Modulate inputs in 960 views. The projection gate is unchanged.

### 21.5 — Impact projection accounting resolved

The original producer clears both parts at 004C1F22 and 004C1F2E.
For the first part (blend 5, ShadowProjection), a zero return at
004C297F skips clipping and the vertex write at 004C2F69. For the second
(blend 6, Modulate), a zero return at 004C3613 skips 004C367E.
These are independent surface queries. At a 50 FPS cap the first probe
lost 38 and 62 inputs on one projector. All 100 had empty query results.

Impact loop audits enable `FO2_AUDIT_PROJECTORS`. The player check requires
the same eight paired projectors in every completed view, full initial
coverage and both queries for each. The unused single-material node is
excluded. Only one projector may have empty results in this parked grid.
A positive query must produce the expected vertices, including the first
part's clipped triangles. A pause can retain geometry until the next clear.
Each view must submit exactly its nonempty parts by program. Complete
windows must also match slot 4 inputs, native routes and accepted ranges.
Other scenes retain their existing baselines.

Five production repeats capped at 37, 45, 50, 59 and 60 FPS covered
4,200 views, with pause at 45 and 60 and short FIFO at 50 and 60.
All 33,516 ShadowProjection and 33,283 Modulate inputs reached submission.
The 84 and 317 empty results account for the difference from 33,600
per program. No geometry, physics or rendering behavior was changed.

### 21.8 — Derby projection accounting

Derby and Impact now share the per-camera check from 21.5. Run
`scripts/check_native_races.py --case derby --audit-loops --audit-graphics player`.
Archived Derby logs without projector evidence cannot certify the new check.

Four production runs on the original Derby grid covered both FIFO sizes,
with and without pause. Seventeen additional runs varied yaw, frame cap
or the order of the eight starting positions on isolated grids. Across
20,280 complete camera views, 162,240 ShadowProjection and 162,187
Modulate inputs matched the native routes and accepted submissions.

The 116-degree grid with the spawn list rotated left by two places
produced seven Modulate draws in views 616–668. The same projector
returned zero triangles for that part in all 53 views. All eight shadows
remained present. Starting position varies between runs, and the 21.7
logs lack query evidence to classify their exact misses. A modified copy
of the new trace failed on a positive query with zero vertices, a missing
draw and an extra draw. The five 21.5 Impact traces still pass.

## R8 — RT water mask in Derby

Observed during [19.1](scene-dependencies.md) with the macOS developer
player and `scripts/check_native_races.py --audit-rt --case derby`.
The RT backend reported secondary hits in four samples. The same-frame
comparisons at 381, 412 and 947 found zero significant changes on pixels
classified as water. The inspection mask reported zero water pixels, while
the non-water counts were 2, 31,925 and 5,863. The trace proves execution
only. Check a camera with confirmed visible water, compare the inspection
mask with the actual receiver mask and inspect the composite before
attributing this to a rendering bug. Retest when migrating the RT collector.

In 20.7 Derby the opaque cue was still empty. The visible receiver
counter, however, was nonzero. At frame 947 the normal and short FIFO
had 4,710 and 4,742 receiver pixels, with 146 and 179 water changes of
at least three levels in RT versus SSR. Frames 411 and 408 had 61,111
and 61,051 receivers but zero such changes. A zero opaque cue alone
cannot establish that the water composite failed.

## R9 — Rocket native group refusal

The first parallel 19.2.1 production run with the four 19.1 cases stopped
in Rocket after frame marker 1336 with "Native group declined". The last
completed 720 views reported 311,058 native quads, zero invalid queues and
zero sort fallbacks. The failed group belongs to the sorted scene dispatch.
Its pass, slot, material and refusal reason were lost with the partial
audit window. The relationship to billboard changes is unknown.

Both isolated and parallel repeats passed 1,200 views including reset
and fade with the same binary. Stage 20.1 now logs the refusal before the sorter throws.
The [injected driver refusal](architecture-20.md#first-view-rejection-check)
confirmed first-view reporting. Keep the strict failure and retain the
next spontaneous Rocket diagnostic for investigation.

Stage 20.4.3 captured a spontaneous refusal during a 1,024-slot Rocket
repeat. Reset was pressed at frame 1353. The last completed camera
window had 720 views, 395,757 sorted and consumed records and no declines.
The game stopped after frame marker 1369 with the following diagnostic.

```text
[FO2 GROUP FAILURE] view=770 pass=00557060 slot=0 material=372f1980 route=mesh target=781f23f678 upload=78660 started=0 reason=material
```

In [scene capture](../runtime/guest/scene_capture.inc), slot 0 reached
material selection but had no resolved base color. Slot 0 has no packed
alternative here. No packed group had started. This identifies a mesh
refusal outside the slot 17 driver path. It does not establish that the
older failure had the same cause. Next capture the shader IDs, blend,
flags and texture handles at this branch to separate an unrecognized
material from a missing texture. Keep the strict refusal.

A 20.7 production repeat stopped after marker 1326 at view 726,
pass 00557060, slot 0, material 11f9f160, mesh route, upload 75183,
started=0, reason=material. This predates the new slot-0 diagnostic
for shader, blend, flags, texture wrappers and handles. Capture those
on the next refusal before changing material acceptance.

### 21.1 — Reflection-only static windows fixed

Timberlands surfaces 15 and 663 share `dyn_logloader_two_modern_windows`.
They were the only slot-0 track surfaces observed without a base map.
Both had layout 0x152, stride 36, shader 34, family 0, blend 0, flags
0x30, a null base wrapper and a live reflection cube in texture slot 1.
The opaque mesh route required a base map. The native window program
already [handles the absent map](renderer-dependencies.md)
but the native sorter could not dispatch it from bucket 0.

A temporary producer probe appended these two real surfaces to the
view-20 bucket after primary assembly and before sorting. The unpatched
route stopped at 00557060, slot 0, started=0, reason=material. With
the fix, both FIFO sizes reported one queued group and two accepted
program-19 draws in scope 0. Both Rocket runs completed ten windows
with no rejected draws. The probe was removed. Both ordinary runs then
passed 1,200 views each without encountering those windows. The Metal
pixel test also passed with an unbound base map. The historical logs
lack wrapper IDs and cannot prove that every refusal had this cause.

The classifier requires the opaque shader/family, a genuinely absent
base wrapper, a cube handle and a matching live Window effect. Normal
geometry, texture and program validation remain active. Reader and
material group tests cover this signature, missing or mismatched
resources and the native world cursor requirement. Retain the strict
failure log for other signatures.

## R10 — Rocket flare count

In 19.6.5 the strict one-flare-per-view assertion failed in the first
parallel run (1,074 requests in 1,200 views) and the isolated repeat
(1,137 in 1,200). In both runs the queued flare count matched requests,
and all native pass starts, draws and ends matched. The final parallel
run had 1,200 requests and passed. The isolated run had 113 and 64
requests in windows 6 and 7, with 120 in every other window. Captures
show the car off track on a slope, then the reset blackout.

Run the Rocket reset scenario and sample the flare visibility decision,
camera direction and reset state per view before the overlay upload.
Determine whether the missing requests are expected before changing
the assertion. The present evidence does not establish a rendering loss.

The parallel 20.1 run with a 1,024-slot FIFO had 1,152 flare requests
and matching submissions over 1,200 Rocket views. All 30,511 overlay
inputs matched uploads. The isolated repeat reached 1,200 flares.
The input threshold remains unchanged.

In the first 20.3 parallel run with 1,024 slots, Rocket issued 1,076
flare requests in 1,200 views. All 1,076 were queued, and all 30,042
overlay inputs matched uploads. The repeat reached 1,200 requests.

In 20.4.1 parallel Rocket, 877 flare requests matched 877 submissions
over 1,200 views. Reset input was held at frame 1342 and released at
1362, but the packed reset and fade assertions also failed. All 9,552
draws of each projection program matched in completed Present windows.
The same binary passed in isolation, including 1,222 faded paint draws
and 94 faded driver draws in the report at frame 1500. Whether the
missing fade shares a cause with flare visibility remains unknown.

In 20.4.3 the initial Rocket run requested and queued 1,181 flares over
1,200 views. It exercised 101 faded driver poses. The second run requested
and queued 875 flares and did not exercise the packed reset or fade.
The new pose coverage check failed as intended. It did exercise 372
driver mask draws. All available driver inputs matched in both runs.
A third Rocket run had 1,085 matching requests and submissions and 101
faded poses. Subsequent completed runs at both FIFO sizes passed the
unchanged thresholds. A separate interrupted run is recorded under R9.

In 20.5.3, Rocket requested 1,085, 1,074, 1,183 and 1,073 flares in
four runs of 1,200 views. Each count matched the queued flare program.
In the last small FIFO run only windows 6 and 7 had fewer requests
(53 and 60), around the turn and reset at frame 1351. A standard FIFO
repeat reached 1,200. The earlier 1,183 result also used the standard
FIFO. The association with camera visibility is still unconfirmed.

In 20.6.1 parallel Rocket requested 1,034 flares over 1,080 views and
queued all 1,034. Only the standalone draw threshold failed. An isolated
repeat with the same binary and 1,024-entry FIFO requested and queued
1,200 over 1,200 views. The threshold is unchanged.

In 20.7 the normal FIFO had 953/1,080 and 1,090/1,200 flare requests
per view count, with 977/1,080 in a layer capture. The short FIFO reached
1,080/1,080. All requests matched submissions. Keep the threshold.

### 21.2 — Camera-dependent flare coverage resolved

A temporary stack trace at quad append identified 004CBBDA → 00596980
→ 00597028 → 005AB4C0. The producer compares projected depth at
00596BEE and can return at 00596BF9 before setting up the overlay.
Further checks gate an enable field, a nonempty element list and the
per-element intensity. The observer records the actual branches taken
and leaves all x87 math and visibility decisions untouched.

In the first instrumented Rocket run the depth branch skipped 5 views
in window 6 and 64 in window 7 around reset (frames 1350–1371).
The other 1,131 views each requested and queued a flare. In paired
normal and 1,024-entry FIFO runs, each had 115 depth skips and 1,085
accepted flares in 1,200 views. No other early exits or per-view
mismatches occurred. Derby skipped all 960 at depth, Impact skipped
902 of 960 and Stunt drew all 960.

The audit requires exactly one producer decision per camera and
matches it against the effect requested at upload and the accepted
scope-22 program 13 in that camera. Only the depth branch accounts for
a missing draw in these scenarios. Rocket must exercise visible flares
and Stunt still requires one per view. A complete audit requires a
rebuilt player with the decision counters. Earlier logs remain readable.

### 21.6 — Derby intensity branch observed

In a parallel production run with a 1,024-entry FIFO, Derby reached
the dim branch once in camera window 6 and three times in window 8.
Of 960 views, 834 skipped at depth, four produced no quad above the
intensity threshold and 122 requested and submitted a flare. There were
zero per-camera mismatches. HDR passed. The standalone draw audit still
rejects non-depth skips. The isolated repeat passed with all 960 skips
at depth. Recheck the intensity branch before changing the audit.

### 21.7 — Derby flare intensity verified

After x87 conversion the producer loads the low byte at 00596E07.
The unsigned comparison at 00596E0B skips a quad for values 0 or 1.
The audit reads the byte once per element and checks the number tested
against the original list length at 00596DBF. Every element above 1
must correspond to an uploaded flare quad in the same camera. The
existing request and accepted program checks still operate per batch.

At 21.7 only Derby accepted a dim skip. See 21.9 for Rocket and Impact.
The check requires a complete nonempty list,
peak intensity at most 1, no bright elements, no flare upload and no
accepted flare draw. A historical dim count without verification still
fails. Disabled effects and empty lists remain failures in every case.

To exercise the boundary, use a temporary copy of the Derby puddle
grid with all eight yaw values set to 120.2 degrees, the normal drive
timeline and a 1,024-entry FIFO. One macOS run had 448 dim views and
512 visible views out of 960. The five angles 120.2, 120.6, 121, 121.4
and 121.8 all passed. A wider sweep added 28 dim views. All 476 dim
views tested all 16 elements, peaked at 1 and emitted zero bright quads.
The flare checks passed in all 25 Derby runs including five unmodified
grids. No grid or gameplay changes are required for normal runs.

Separate observations on modified grids only: at 116, 118 and 122
degrees the Modulate projection inputs fell short by 8, 8 and 3.
Two experiments with the shorter Rocket reset timeline missed the
sampled throttle check. Neither assertion was changed.

## R11 — Derby pause standalone count

### 21.3 — Pause coverage resolved

The original 20.7 interpretation mixed eight complete Present windows
with nine complete camera windows. Scope 23 had 962 Masked submissions
in 1,080 camera views. The two windows around pause contained 94 and
28 draws, leaving 118 views without the minimap. A repeat produced
94 and 26 in those windows. No duplicate draws were found.

A temporary trace linked program 12 to the HUD path through 004B88D0,
004C5AE0 and 004C6ED0. Captures confirmed that the standings menu
replaces the minimap. The menu flag was also set for the first two
views of a probe while the map was still requested and drawn.

The loop audit now counts masked material requests before pass setup
and matches them to accepted draws per camera. A missing request counts
as a pause skip only if the menu flag was set for that view. In map
scenarios only explicit `--pause` runs can use these skips. They must
cover both states. Stunt retains its one-water-draw requirement.

| macOS Derby | Camera views | Map requests | Accepted | Paused without map |
|---|---:|---:|---:|---:|
| Normal | 1080 | 1080 | 1080 | 0 |
| Pause | 960 | 839 | 839 | 121 |
| Pause, 1024 slots | 960 | 843 | 843 | 117 |

All three had zero per-camera mismatches. Paused Stunt also passed
with 960 water draws across 960 views.

## R12 — Rocket reset and fade coverage

In 21.2 the parallel 1,024-entry FIFO run pressed reset at frame 1342
and released it at 1363. The packed reset, driver pose and faded paint
and driver coverage checks failed. The only flare depth skips occurred
later, in windows 9 and 10 (95 and 120). All 985 requested flares
were accepted. Earlier reset coverage misses are recorded under R10.
Check whether the game accepted reset before investigating fade draws.
Retain all three assertions.
An isolated repeat on the same build and FIFO size passed all three over 1,200 views.

### 21.4 — Manual Rocket reset coverage

The old script held the throttle through Reset. In three diagnostic runs
the game saw the key and rendered a fade without entering the manual
request branch. An automatic recovery can therefore satisfy the old
check. The historical miss has no decision trace to identify its cause.

The Rocket test now brakes briefly before pressing Reset. Read-only
macOS probes record the human input (46C9F2), manual request (46CBC7)
and reset timer activation (46ED51). The race check correlates these
with the key interval and subsequent grouped fade. Packed materials,
driver pose and both blended draw counters remain required.

Four concurrent production runs with loop and player graphics audits
(two default and two 1,024-entry FIFOs) passed all ten windows each.
Activation followed input by one present and grouped fade followed
activation by 30 presents. Each window ending at frame 1500 reported
1,313 faded paint and 101 faded driver draws. These timings are
observations, not required frame offsets.

## 21.9 — Scripted throttle and stage 21 review

The short Derby experiments in 21.7 held the gas key from 4.0 to 6.8
seconds after readiness. The host clock and physics ticks have different
origins. In the two misses the samples at ticks 500 and 1000 bracketed
the intended press. The old logs cannot confirm what the car received
between those samples.

The isolated Derby and Impact checks now require both host edges and
a full-throttle transition on the unique human car inside that interval.
Ten short Derby repeats at 30–60 FPS passed. The old periodic sample
also happened to catch these ten runs. Deleting the in-interval event
in copies of their logs made all ten fail, even though later full-throttle
events remained. A fixture covers a complete press between samples.
No input timing, driving rules or rendering behavior changed.

The initial normal FIFO Rocket run reported a dim flare at view 723.
All 16 intensity bytes were tested, the peak was 1 and no quad was due.
The other 1,199 views had 50 depth skips and 1,149 matching submissions.
A second run caught the same boundary in Impact at view 731, with 16
elements, peak 1, 918 depth skips and 41 matching submissions in 960 views.
The same verification now applies across scenes. Rocket still requires
visible flares and Stunt requires one per view. Removing verification or
adding an unmatched skip fails each recorded trace.

| Stage | Result |
| --- | --- |
| 21.1 · R9 | Routed reflection-only static windows through the native material path. |
| 21.2, 21.7, 21.9 · R10 | Matched flare submissions to per-camera depth and intensity decisions. |
| 21.3 · R11 | Accounted for paused minimap visibility. |
| 21.4 · R12 | Traced manual Rocket reset from input through acceptance and fade. |
| 21.5, 21.8 · R7 | Checked projected geometry in Impact and Derby. |
| 21.6 · R6 | Captured visibility with the queued frame during HDR changes. |
| 21.9 | Matched scripted acceleration to human car controls. |

Final macOS production runs passed all eight combinations of Derby,
Impact, Rocket and Stunt with default and 1,024-entry FIFOs. Across
71 windows (8,520 audited views) there were no declined ranges, strict
drops, HDR misses or group or single fallbacks. No dim views occurred
in this final batch. The two earlier traces exercise that boundary.

This closes the stage 21 scenario review. Separate follow-ups remain for
R5 concurrent surface access, R1 process-wide leak checks and R2 token
reuse. The production matrix does not cover developer RT (R8) or iOS.

## 22.1 — Plain surface unlock ordering

The guest lock selector previously dispatched plain surface locks to
the render worker but finished the mapping on the guest thread. With
asynchronous locks enabled, the CPU fixture caught the unlock passing a
queued read. TSan reported a four-byte race between TextureData::readLevel
and PixelMapping::finish on the same mapping counter. The object table
mutex did not protect the worker's pixel access. This was a controlled
reproduction with a queued read during a lock. No specific gameplay
failure has been attributed to it.

Removed the plain surface registry and shortcut. The existing ordered
resource path now covers copy-back, mapping completion and guest buffer
release together. This adds a synchronous wait on plain surface unlock.
Eligible texture levels still use a guest shadow and FIFO upload.

The memory check sends lock and unlock through fo2SubmitSurface for a
4×4 standalone view and a texture child, 64 times each. A read queued
inside the interval must be rejected for a direct mapping or see the
previous committed value for a shadow. A read queued after unlock must
see the new value. The fixture also checks retirement across worker
restarts. The existing upload rejection and cleanup tests run alongside it.

The [memory commands](architecture-20.md#2022--bridge-resource-lifetime-checks)
passed with both lock modes in production and with separate TSan and ASan
instrumentation of d3d9_bridge.cpp and metal_adapter.cpp. The race runs
use uninstrumented production binaries. The harness clears inherited
FO2 variables, so use the explicit switch to disable shadows.

```sh
python3 scripts/check_native_races.py --jobs 4 --small-fifo --audit-loops --audit-graphics player
python3 scripts/check_native_races.py --jobs 4 --small-fifo --sync-surface-locks --audit-loops --audit-graphics player
```

Both four-case matrices passed on macOS with 1,024 FIFO entries. The
default run and the synchronous rerun each covered 4,320 audited views
with zero declined ranges, strict drops, HDR misses or fallback draws.

## R13 — Intermittent Stunt automation readiness

The first parallel run with --sync-surface-locks entered the Stunt scene
at frame 371 but timed out after 180 seconds. The capture at frame 10,110
shows the Stone Skipping tutorial waiting for Continue or Skip. The
race-rendering assertion also requires readiness and failed with it.
The isolated repeat passed (ready at 390) and so did the parallel repeat
(ready at 400). No link to surface ordering has been established.
A visible Stunt scene can outlive active physics during tutorials.
Trace physics timestamps and pause flags alongside RaceScenario::tick.
Check when the tutorial appears relative to the half-second readiness
window before automating confirmation. Preserve the active-play check.

## 22.2 — Upload ownership and shutdown

A failed endMipWrite could erase the lock before validating the DXT
level, leaving no owner for the guest bytes. A scope guard now owns the
span until publication. Reserve the retirement record after flushing
earlier work and before submitting a decoder. Roll back the reservation
if submission fails. The FIFO head after publication fences reclamation.

The bridge clears surface shadows at shutdown, including locked ones
abandoned when guest threads exit. The decoder pool now joins its workers
after the render queue drains. Worker exceptions propagate through finish
so the render command releases its payload on failure.

The CPU fixture covers a malformed mip before publication, mapped raw
and decoded upload failures, worker decode failure, shutdown with a live
mapping or shadow, and two cycles of 128 queued DXT uploads followed by
stop without an explicit consumer fence. It checks guest allocations,
pins, storage ownership, compressed shadows and pool shutdown. Targeted
ASan and TSan runs instrumented d3d9_bridge.cpp and metal_adapter.cpp.

Run macOS process checks after a production build. These inspect the
test executables at exit. They do not measure a whole gameplay session
or GPU residency. Reachable caches also need the ownership assertions.

```sh
for n in 0 1 4; do
  for locks in 0 1; do
    SDL_AUDIODRIVER=dummy FO2_QUEUE_BITS=10 NFSU2_DECODE_THREADS=$n \
      FO2_ASYNC_SURFACE_LOCKS=$locks leaks --atExit -- work/production/fo2-diagnostics --metal-check-memory || exit 1
  done
done
SDL_AUDIODRIVER=dummy FO2_QUEUE_BITS=10 MallocStackLogging=1 \
  leaks --atExit -- work/production/fo2-diagnostics --metal-check
```

All six memory checks reported zero leaked bytes. The GPU check passed
its functional assertions and reported the two MetalFX allocations below.
Derby, Impact, Rocket and Stunt passed on the 1,024-entry FIFO. Across
4,200 audited views, there were no declined ranges, strict drops, HDR
misses or fallback draws.

## R14 — MetalFX temporal scaler allocation

On this Mac the Metal test creates a scaler for each of two resolutions.
Both 640-byte leak stacks lead to the MetalFX temporal scaler initializer. The
[standalone control](../tests/metalfx_lifetime_check.mm) links only Apple
frameworks and verifies weak references clear after each autorelease pool.
Creating zero, one and four scalers produced 0, 640 and 2,560 leaked bytes
respectively. This scales with scaler creation. The renderer reuses the
scaler while input and output dimensions and depth format stay unchanged.
Keep resize coverage and recheck when changing the OS or MetalFX path.

```sh
clang++ -std=c++17 -fobjc-arc tests/metalfx_lifetime_check.mm \
  -framework Foundation -framework Metal -framework MetalFX -o work/production/check-fx
for n in 0 1 4; do
  MallocStackLogging=1 leaks --atExit -- work/production/check-fx "$n"
done
```

## 22.3 — Descriptor reuse

The 20.2.2 fixture showed that a global publication count could give a
replacement at the same address exactly the old descriptor. A cached
address and descriptor could then pass the state-block check. This was
a forced collision. No gameplay failure has been attributed to it.

The four-byte guest ABI and method numbering are unchanged. Each guest
address has a 20-bit generation sequence shared across kinds. Reacquiring
a live object keeps its descriptor. The bridge tracks one counter per
distinct graphics address until guest shutdown. After the last generation
retires, the bridge clears the guest word and reserves that allocation
until shutdown. Other addresses continue to work. All publication and
retirement changes use the existing object table mutex.

The setup, surface, resource, device and state hooks validate a declined
graphics call before converting the descriptor to a kind-only indirect
method. A stale pair stops the invalid call before it can reach the
replacement. Raw addresses alone carry no generation, so this cannot
detect an old pointer whose caller already reloaded the new descriptor.
Queued work still uses native resource ownership.

Device and surface caches retain a 64-bit creation serial. Stale surface
shadows are discarded even if still marked locked. A final guest release
with an outstanding native pixel mapping takes the ordered path so the
render worker can discard it before returning the address to the heap.

The [CPU memory check](../runtime/guest/d3d9_bridge.cpp) forces the
original global serial gap, attempts a stale Apply, checks FIFO and
reference counts, and exercises every generation at the same address.
It checks the last allocation is freed at teardown, a locked shadow
cannot survive a 2³² serial gap, and a replacement surface cannot unlock
the previous mapping.

The macOS production memory check passed with both lock modes and
1,024 FIFO entries. Each process reported zero leaked bytes at exit.
Targeted bridge and adapter ASan and TSan runs passed both modes.
The Metal functional check passed. Derby, Impact, Rocket and Stunt
passed with the default settings and with --small-fifo --sync-surface-locks.
Across 8,640 audited views there were no stale descriptor errors, declined
ranges, strict drops, HDR misses or fallback draws.
