# 23.5.1 — Resource ownership audit

[Site ledger](resource-ownership-23.csv) covers the 115 unique player hook
addresses (591 generated copies) in the 23.4.15 inventory. It groups by
operation and likely owner, preserving the original hook and slot. The
group is a migration boundary. A release PC alone cannot identify a live
object. Twelve release rows are candidates by surrounding code and four
are unresolved. All 28 RESOURCE_REF sites are releases. Acquisition also
happens internally when publishing an existing object.

## First migration — temporary color copies

Both paths in the compiled recomp_0023_models.c contain six operations.
Only four per row appear in the ledger. The two middle lookups are
still indirect in the production input.

| Path | Read color 0 | Surface desc, slot 12 | Texture level, slot 18 | Transfer | Release destination | Release source |
|---|---|---|---|---|---|---|
| A | 005A9C3F | 005A9C59 | 005A9C9E | 005A9CC6 | 005A9CD3 | 005A9CDD |
| B | 005AA3E0 | 005AA3FA | 005AA445 | 005AA46D | 005AA47A | 005AA484 |

Source and destination locals are respectively esp+0C and esp+10 in A,
esp+20 and esp+28 in B before transfer arguments. Both paths use the
source description to build rectangles and obtain a destination from
the texture field at +50 hex. Negative description or level results
branch directly to the return at 005A9ED1 or 005AA71C after acquiring
the source. These edges bypass the visible release pair. This is a
potential leaked reference on failure. No failure was reproduced.

In [queueSurfaceDevice](../runtime/guest/d3d9_render_thread.inc), even
a known color binding publishes a guest surface. Unknown state needs
the ordered query in [fo2SubmitSurface](../runtime/guest/d3d9_bridge.cpp).
queueSurfaceTransfer snapshots the rectangles and filter, rejects
identical surfaces and unsupported operations, invalidates shadows and
queues borrowed pointers. Retiring the descriptor cannot end storage
lifetime before the FIFO consumes the transfer.

For 23.5.2 first exercise both paths explicitly. Compare source dimensions,
rectangles, destination pixels and return state with known and unknown
bindings. Test alias, failed description, unavailable destination,
unsupported transfer and immediate release across arena reuse. Acquire
scoped native views, pin both through consumption and unwind partial
acquisitions on every exit. Keep ordered fallback until covered. Removing
all eight hooks would leave 107 only if no other sites change. Also verify
the four indirect calls disappear from these paths.

## Other owners and readers

* **Startup and teardown** — 34 sites including two adapter opens, 29
  setup calls and three releases. Device creation at 005A6B95 records
  the frame context. Slot 4 at 005A6BA8 reads device texture memory,
  whereas 005A5887 counts adapters. Keep global 008DA788 and final
  device release until 23.6. Slot 86 at 005ACDD5 creates a vertex
  declaration and belongs with layouts.
* **Textures and surfaces** — 005AD99A and 005ADB0D create 2D and cube
  storage. Level views can survive release of their parent. Preserve
  attachTextureSurface child counts, face, mip, staging memory and DXT
  data through final unlock. The plain surface path at 005AAF6D and
  005AB080 needs separate readback coverage. Check screenshots and
  texture update at 005AEAB4 independently of render target copies.
* **Geometry** — six buffer factories, six map/unmap sites, five binds
  and three draws. Trace lockBufferAsync through unlockBufferAsync,
  queueBufferUpload and [group submission](../runtime/guest/group_submission.inc).
  Retain buffer identity and mapped ranges through the last queued draw.
  Test discard, repeated binds, index offsets and reuse after unload.
* **Materials** — inspect fo2BindPackedMaterial and the scene resource
  registry alongside layout creation. Packed bindings and cached draws
  can outlive producer state. Test replay after a descriptor address
  is reused with another serial. Resolve 005AC4BF, 005AC501, 005ACE0A
  and 005ACE17 by receiver identity before assigning their owners.

[Object publication and retirement](../runtime/guest/d3d9_bridge.cpp)
deduplicate storage identities and track guest references separately from
children. retireGuestObject waits for both counts to reach zero, removes
registry entries, frees staging and descriptors, advances the retirement
epoch and can recursively retire the parent. queueLastRelease checks live
mappings. fo2ResourceRef declines final device release. Follow both queued
and synchronous retirement when validating teardown.

The hook scan also misses typed calls. Counting non-extern call expressions
in the two generated model and material inputs gives 2 fo2_texture_levels,
104 fo2_texture_extent, 107 fo2_locate_upload, 54 fo2_upload_mip,
53 each fo2_begin_mip and fo2_end_mip, and 1 fo2_copy_texture. These
are generated occurrences, including duplicated code. See
[guest rewrites](../scripts/refresh_guest_hooks.py) for guarded paths.

## macOS Derby evidence

Both production player transitions passed all seven samples with no
indirect graphics dispatches. Exit ended at frame 1354 with menu/race/visible
1/0/0. Restart ended at 1373 with 0/1/1.

| Run | Frontend / race frames | Locks / unlocks | Mip begins / ends | Texture copies | Target pairs / mip targets | Releases |
|---|---:|---:|---:|---:|---:|---:|
| Exit | 818 / 626 | 8863 / 8863 | 486 / 486 | 484 | 626 / 5008 | 278 |
| Restart | 380 / 1077 | 13622 / 13622 | 272 / 272 | 271 | 1060 / 8480 | 67 |

Resource totals sum the 12 reported intervals per run. Partial tails
are excluded. Every openRects sample was zero. Surface transfers were
zero in both runs. The exit interval reported between transition samples
4 and 5 contains 211 releases. Restart showed no further releases in
reported intervals after step 0. A release count cannot measure live
storage or prove a leak. For that, track kind, address, serial, parent,
mapping and last queued reader through a drained FIFO across repeated
transitions, separating retained menu resources from race allocations.

The separate graphics-sites player passed cold-surface exit with 811
frontend and 628 race frames. Of 115 player sites, 47 were accepted,
68 unobserved, zero declined and zero indirect targets recorded. These
include 2 opens, 23 setup, 10 resource operations, 4 releases, 5 binds,
3 draws and **zero of 21 surface hooks**. The four observed releases
were 005A5975, 005AD84F, 005B0C12 and 005B0E72. The probe deduplicates
by generated location and outcome. All first observations appeared by
the frontend marker at frame 375. It cannot attribute later releases to
a PC or show that an unobserved path is dead. Typed texture copies do
not exercise the two color transfers. No pixel or mobile validation.

## Reproduction

Run from the project root with prepared production content.

```sh
python3 -B scripts/fo2_abi_inventory.py --out work/abi-inventory/23.5.1
python3 -B scripts/check_native_races.py --case derby --transition exit --audit-graphics player
python3 -B scripts/check_native_races.py --case derby --transition restart --audit-graphics player
python3 -B scripts/build_macos.py --production --graphics-sites
FO2_AUDIT_LOOPS=1 PYTHONPATH=scripts python3 -B - <<'PY'
from check_native_races import run_case
from pathlib import Path
import tempfile
player = Path('work/graphics-sites/fo2').resolve()
out = Path(tempfile.mkdtemp(prefix='audit2351-', dir=player.parent))
print(out / 'derby/session.log', flush=True)
assert run_case('derby', player, out, audit_graphics='player',
                transition='exit', cold_surfaces=True)
PY
python3 -B scripts/graphics_sites.py --log "$SESSION_LOG" --csv work/abi-inventory/23.5.1/sites.csv
```

Set SESSION_LOG to the printed path before the last command. Join hooks.csv
to sites.csv by address and hook, checking slot and generated line count.
Exclude compiler-only d3dx units. The ledger records this snapshot with
manual ownership annotations. A zero in both outcome columns means
unobserved. Rebuild the probe and regenerate logs together after changes.
