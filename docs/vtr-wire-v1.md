# VTR v1 transport — native live CV wire format

**Status:** The native VTR path is integrated into live Reg, including exact-frame playout and native journal/replay. CVM1 is legacy only. This document describes the format and retains earlier codec/design detail; implementation-status claims in historical sections are not current. Operational deployment: [VTR configuration workflow](VTR_CONFIG_WORKFLOW.md). Current implementation: [VtrWire.cpp](../src/vtr/VtrWire.cpp), [VtrReceiver.cpp](../src/vtr/VtrReceiver.cpp), [VtrUdpInput.hpp](../src/vtr/VtrUdpInput.hpp), and [wire tests](../tests/vtr_wire_tests.cpp). KGT1 and source FrameKey identity are unchanged.

## Logical frame (little endian)

VTR1 magic, u16 version=1, u16 header size=76, u32 total size including CRC;
u64 sender session, u64 stream_epoch, u64 frame_id, u32 sequence;
u64 exact catalogue hash, u64 CV begin ns, u64 CV end ns; u32 source width,
u32 source height, u16 item count, u16 reserved=0. Final u32 CRC32C.
Session is nonzero and changes when the sender restarts. Stream epoch is
nonzero. Sequence wraps independently of FrameKey and is not correspondence.
Timing is diagnostic only. A complete empty scene is distinct from loss.

Each item: u16 Output ID, u8 geometry tag, u8 flags (0/1 observation
present), u32 body byte length, body. If present, observation precedes
geometry: u64 ID, u16 class, u8 scope (0 frame-local, 1 persistent),
u8 lifecycle (0 unspecified, 1 tentative, 2 confirmed, 3 lost),
u8 geometry state (0 observed, 1 propagated, 2 predicted, 3 held),
u8 attributes (bit0 detector provenance, bit1 selected, bit2 weak),
u16 reserved=0, f32 confidence [0,1]. Scope is explicit, not ID bit encoding.
An observation is attached to one BBOX item. Benchmark bbox_iou requires
observation metadata and an in-frame rectangle; diagnostic BBOX need not
have an observation. Hidden outputs still participate in analytics.
No CVM1 bits or algorithm names in this contract. Reg analytics use catalogue-defined benchmark/semantic inputs; consult the live implementation and tests for mapping and chart behaviour.

Geometry tags:
1 BBOX: four f32 (min x,y,max x,y), u16 label byte count and bytes.
2 path: u16 count followed by f32 x,y pairs (catalogue distinguishes line,
arrow, polyline, convex polygon).
3 ellipse/circle: f32 center x,y,rx,ry.
4 marker: f32 x,y.
5 text: f32 x,y then u16 text byte count and bytes.
6 raster: u32 width,height, u8 codec (0 raw U8, 1 RLE), remaining bytes.
RLE is repeated u16 nonzero count and u8 value, row-major across rows;
must expand exactly to width*height and be smaller than raw. Encoder chooses
raw when RLE is not beneficial. Strings are bounded, strictly validated Unicode scalar UTF-8 without NUL.
All floats IEEE754 binary32. Source pixel geometry and existing catalogue
visibility/order rules are used. Decoder checks limits before allocation,
CRC, sizes, reserved fields, enum ranges and catalogue compatibility.
Frame ceiling 18 MiB, expanded raster budget 16 MiB, scene limits unchanged.

## UDP fragment envelope (VTF1)

Every datagram is <=1200 bytes (including 44-byte header and CRC).
Magic VTF1, u16 version=1, u16 header size=44, u64 session,
u64 epoch, u64 frame ID, u32 sequence, u32 total logical frame size,
u16 zero-based chunk index, u16 chunk count. Chunk payload up to 1152 bytes,
last chunk exact remainder, trailing u32 CRC32C. CRC32C known vector
"123456789" = E3069283. No native struct serialization or IP fragmentation.

Receiver is single-threaded per explicitly configured session. Up to four
pending frames and 32 MiB of compressed frame buffers; oldest pending evicted
under pressure. 150 ms deadline from first received chunk (not extended by
duplicates). Out-of-order accepted, identical duplicates ignored, conflicting
duplicates discard frame. Recent 128 completed/expired/evicted identities
suppress retransmission; not a persistent anti-replay mechanism. Completed
inner/outer identities must agree. No partial scene publication. Reset
clears state and changes catalogue/session. CRC is not authentication; use
controlled LAN only. Source endpoint authorization and live Reg application wiring are pending.

The packetization ceiling is a validation bound, not a throughput guarantee.
FullHD raw U8 masks are expensive on UDP; RLE helps only spatially coherent
masks. Before production, measure LAN bandwidth, loss, reassembly latency and
CPU cost on Jetson; consider independent optional raster delivery or stronger
compression without changing FrameKey semantics. Do not equate loss with
empty detections. No head-of-line retransmission in this transport.

## Migration gates

1. Native scene + observations through UDP loopback and exact-key store (implemented).
2. Replace live Reg store/synchronizer input with VTR Frame; same-key newer
   sequences replace pending snapshots; separate scene/analytics visibility.
3. GT chart: use output identity and typed observations, retain exact KGT1 join.
4. VTR journal/replay: preserve catalogue bytes, frame payload, receive timing,
   exact key and resource limits; no mandatory old CVM1 record reader.
5. GPU texture compositor and Jetson sender; performance/hardware qualification.
6. Delete CVM1 sender/receiver/protocol/style resolver only after parity.

## Native receive/store checkpoint

`UdpInput` polls a real UDP socket and inserts complete validated frames into
`FrameStore`. Store queries are mutex-protected, immutable shared snapshots
keyed by exact FrameKey; newer wrapping sequences replace same-key snapshots.
A newer replacement is newest in insertion order. Defaults are 128 frames
and 64 MiB estimated owned capacities (excluding external retained snapshots
and allocator overhead). No CVM1 conversion. Oversized UDP datagrams are
received into a full UDP-sized buffer and rejected by the parser. In the live application one receiver thread owns the poll and stats; consumers can query the store concurrently. Native journal/replay is integrated. Tests
send real UDP packets through this class, including sequence wrap, hidden
benchmark observations, empty frames, wrong keys and store limits.

## Live application qualification

Run reg_probe with the existing RTSP/metadata arguments plus
`--vtr-session N --vtr-catalog config/vtr.toml --disable-recorder`.
The nonzero sender session is explicit. This is a mutually exclusive
qualification path; CVM1 is not bound in the same process. Catalogue bytes
are frozen at startup, and changing the editor catalogue requires restarting
both sides with matching bytes. The recording guard is intentional until
VTR journal/replay migration. Live exact sync uses the existing video
buffer and exact-key diagnostics, with native immutable VTR snapshots. A
source-dimension mismatch is dropped. Native GT matching is independent per
benchmark output, even when OSD visibility is false; the existing range
chart groups by output ID and catalogue style. Same-key updates replace a
pending CV observation before GT join, but a completed join is not rewritten.
The last 4096 joined keys prevent recent duplicate joins. The live draw entry
shares the offline ImGui renderer, clips to aspect-fitted video, and bounds
large raster display sampling to 16384 cells (original received data remains
unchanged). GPU texture raster upload and live physical Vulkan qualification
remain pending. No legacy track-history trails are synthesized for VTR.

Coincident VTR GT markers use nested sizes/outer outlines without moving the
actual sample coordinates. Hover prefers a CV hit over an equal-distance GT
point and lists other VTR outputs for the same frame (bounded to eight extras).

## VTR journal and replay

VTR mode supports the existing rolling recorder. The same catalogue byte snapshot
is parsed for reception and stored in each journal; no mutable external TOML is
required by replay. A bounded 64 MiB pending VTR queue shares the existing
blackbox worker; recording does not perform disk I/O on the receiver thread.
VTRJ v1 little-endian: 48 byte header (magic, u16 version, u16 header size,
u64 Unix opening ns, session, epoch, catalog hash, u32 TOML size, u32 TOML CRC32C),
then exact TOML bytes. Each record: u64 receive offset ns, u32 VTR1 length,
u32 CRC32C of first 12 record-header bytes, canonical VTR1 payload including CRC.
Rotate by epoch/session, time or 64 MiB. Publish only finalized .vtrj files;
unfinished .part files are excluded. Current-process completed segments are
pruned by age and 1 GiB budget (active segment and previous runs excluded).
Replay validates all completed segments with one decoded frame at a time,
indexes file offsets, and lazily decodes exact keys, preserving catalogue and
receive offsets. Newer wrapping sequence wins; conflicting sessions/catalogues
for the same key fail closed. Max scan 16 GiB / 1 million records. Replay uses
VTR by default; --legacy-cvm1 temporarily selects old journals exclusively.
No on-disk timing is interpreted as Reg steady_clock across process restarts.

A finalized segment ends with a 16-byte VEND footer (magic, u64 record count,
u32 CRC32C of first 12 bytes), including detection of whole-record truncation.
Replay bounds the number of segments to 4096 and unique catalogues to 128;
identical catalogue bytes are shared across segments. The asynchronous worker
and UDP-to-journal-to-replay visual path have dedicated tests.

## Split optional raster delivery and Vulkan composition

The new sender API wire::fragmentParts emits essential VTF1 first and optional
VTA1 fragment envelopes (raster channel; 44-byte header otherwise
identical) second. The nested logical VTR1 message stays unchanged. Core
contains only vector items, with observation indices remapped; raster batch
contains only raster items and no observations. Legacy monolithic VTF1 remains
accepted during qualification, not a second CV protocol. A complete core is
published immediately even if the optional batch is lost. Each channel has
its own reassembly budget/deadline. Early raster batches have a separate
32 MiB/4-frame/150 ms cache; attached snapshots have a separate 64 MiB budget.
Exact session, epoch, frame ID, sequence, hash, dimensions and CV timing must
match. An optional batch never evicts a core. Late rasters after Exact Sync
consumes a frame cannot resurrect it. One optional batch per revision; loss
within the batch drops that batch, not core. Same-sequence journal augmentation
is replayed preferentially if its core CRC matches; conflicting data reject.
Analytical observations are counted once. This is still one UDP socket: link
saturation and OS queue pressure must be measured, sender must prioritize core.

Vulkan OSD now uses per-video-fence-slot reusable R8_UNORM sampled textures
with view swizzle (1,1,1,R). Host-coherent staging copies are recorded into the
existing video command buffer before dynamic rendering; no steady-state queue
idle, no CPU RGBA expansion, no per-cell geometry. One textured quad per raster
and shared z-order (including interleaving vectors), nearest sampling, exact
video viewport clipping. Up to 16 visible raster layers per slot; excess or
unavailable texture resources are skipped without hiding vectors. GPU textures
are released after the retired slot or backend teardown. SDL remains the CPU reference renderer; actual full-resolution textured-quad
acceptance is performed using Vulkan offscreen readback. Physical swapchain/RTSP
and real Jetson transport remain qualification gates.

Trusted GPU CI also runs an offscreen Vulkan 1.3 framebuffer readback test.
The test uses the production R8 texture upload and draw entry, checks
single-pixel coverage and raster/vector/raster interleaving, and reuses a
retired slot over three frames. It does not test physical swapchain/RTSP.

The SDL experimental texture path was removed after a pixel mismatch; the
production Vulkan test is the texture acceptance oracle. Existing SDL
reference snapshots remain unchanged.

## Independent synthetic qualification source

`python tools/vtr_synthetic_source.py --catalog config/vtr.toml` serves
loopback RTSP/RTP UDP at 1920x1080@60, with canonical RGF1 and KGT1 SEI and
independently encoded VTR VTF1/VTA1 on port 50010, session 42. A generated
static IDR fixture avoids a runtime encoder dependency. The source expects
catalogue outputs 1 (bbox_iou) and 10 (mask); it uses raw catalogue bytes for
the hash. Every 17th core is absent, every 13th available core is empty and
every 11th available raster loses one fragment. It is a qualification source,
not a real detector or network simulator. Trusted GPU CI invokes the source
on ephemeral loopback ports and exercises production RtspDecoder with an
FFmpeg-created headless Vulkan device, UdpInput, Exact Sync, GT history,
BlackboxRecorder, actual MKV file decoder and VTRJ index. A fixed 240-frame
steady-state interval is scored against the known fault pattern; metrics
include decode cadence and decoded-to-playout latency, not physical scanout
or full compositor GPU throughput. No software fallback allowed.

A completed optional raster snapshot may be evicted independently of its core
when newer accepted frames need raster space. This prevents discarded RTSP
pre-roll video from pinning the optional budget. Earlier immutable snapshots
held by the recorder remain valid. A late older batch cannot evict newer
optional data. The core itself is never removed by this policy.

## Native observation diagnostics

The synchronized target snapshot carries the exact FrameKey and sender session;
its native observation fields preserve output ID, ID scope, lifecycle, geometry
state and independent detector/selected/weak booleans. Empty native frames
replace the prior list and retain their identity; clearing on session loss
removes the identity. No CVM1 flags are synthesized. GT matches retain the
same typed state and expose it in the existing hover tooltip. The native-only
plot path does not load the legacy CVM1 palette. Legacy mode remains available
until hardware qualification is complete.
