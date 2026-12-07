# Jetson performance telemetry (KPF1)

Optional datagrams are sent to the VTR destination host at metadata UDP port + 1
(default 50011); same configured VTR session. No VTR catalogue, scene format,
frame-key matching, or overlay dependency is changed. A missing listener or
socket failure does not interrupt vision. Older senders/receivers remain
compatible. Allow inbound UDP 50011 on the Reg machine if needed.

The packet (280 bytes, version 1) contains session, random process run ID,
sender monotonic timestamp, stage mask, and cumulative completed-frame and
timing totals. Reg uses differences on the sender clock (not UDP arrival rate);
packet loss does not turn completed work into missing measurements. A new
process run resets the rate baseline; duplicate/out-of-order samples are ignored.
After two seconds without a valid datagram, current timing/rate is unknown.
An enabled but currently inactive phase has 0 FPS and unknown timing.

CV counts completed detector-worker frames (not transmitted VTR frames).
NN counts completed neural detection frames, with detector wall and TensorRT time.
MOT counts actual tracker updates; wall service time. SOT counts processed
tracking frames, not targets, excluding initialization; exclusive multi-object
GPU time is the sum of per-target inference for that frame.
Segmentation counts sky-model inference, with TensorRT time.
Filter counts classical postprocess frames; elapsed time from segmentation
inference end to result-copy start (includes filtering, sky context, CCL and
GPU/CPU handoff). This is not an isolated Canny kernel timer.
The rates represent actual completed work, not reciprocal latency or video FPS.
Frames without targets are included; dropped/replaced pending frames are not.
