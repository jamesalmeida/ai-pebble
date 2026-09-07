# Live response investigation — September 6, 2026

The root cause of severe repeated puck stutter is still unconfirmed. Three
laptop requests found mild intermittent delivery starvation, but did not
reproduce the severe device behavior. Firmware 39 is already published and
now has its first clean hardware result: James confirmed 39 is installed and
reported no stutter on his latest live retry. This supports the audio-worker
approach but does not yet establish repeatability or response speed. The initial probes made no firmware/backend changes; the subsequent fw 40
diagnostic release is described below.

## USB follow-up

After the requested power cycle, the same USB location reappeared without a
serial-number descriptor. The reader was adjusted to recognize the matching
VID/PID/location and reopened, but VER still returned no data. A bounded
Espressif ROM `read-mac` check with no stub also failed with “No serial data
received.” No flash was read or written. A normal startup reset sequence was
then sent to release the failed ROM attempt; the user's screen confirmation
is still needed. Readers are stopped. These checks do not identify the cause
of the request failures and do not prove the MCU actually restarted.


A new direct USB cable exposed the correct puck as `/dev/cu.usbmodem2101`
(VID:PID 303a:1001, serial matching the repository hardware record). The user
set idle to 15 minutes for capture. Unfortunately, the reader received zero
bytes: neither VER nor two test questions produced logs. DTR/RTS false,
DTR true with RTS false, and one normal USB reset attempt did not restore
output. The reset itself was not confirmed from device logs.

The user reported the first question failed with `net?`; the retry answered
but paused after its first word before continuing normally. This means fw 39
is **not consistently gap-free**, despite earlier clean short/story results.
Neither that pause nor the network error has a measured device-side cause yet.
A full PWR off/on has been requested; verify a boot/VER line before asking for
more test questions. No firmware or backend changes were made.

## Subsequent hardware sequence

James confirmed this four-question sequence on installed fw 39:

| Attempt | Result |
| --- | --- |
| First question after waking | Quick red `net?` |
| Second, short question | Worked perfectly |
| Third, story question | `net?` |
| Fourth, story retry | Fast start, no stuttering |

Successful live playback now has encouraging repeated feedback. Intermittent
request failures remain unresolved. Another sleep was not reported before the
third attempt, so the evidence does not support treating every failure as
post-wake Wi-Fi association. The question's story content does not establish
that response length caused a transport failure.

`net?` is the shared fallback for Wi-Fi readiness, DNS/TCP/TLS setup, upload,
HTTP status (except 413/502), and body-read failures. Firmware 39 already emits
`utter timing stage=wifi|tls|upload|headers|body-error|ok` with stage durations.
Capture those lines and adjacent `wifi ready`, `utter HTTP`, or TLS errors
from a failed attempt and its successful retry. No USB device port is currently
available on the Mac; a USB connection has been requested.

The code audit found a candidate worth checking against the failure stage:
`setIoTimeout(400)` sets the TLS send stall budget, and a timed-out write closes
the connection in [Arduino 3.3.11's secure client](https://github.com/espressif/arduino-esp32/blob/3.3.11/libraries/NetworkClientSecure/src/NetworkClientSecure.cpp#L208)
using the [TLS send loop](https://github.com/espressif/arduino-esp32/blob/3.3.11/libraries/NetworkClientSecure/src/ssl_client.cpp#L397).
This could explain a quick **upload-stage** failure; it is not a diagnosis
without a failed-turn log. Preserve cancel responsiveness when addressing any
confirmed timeout. Do not retry a potentially accepted HTTP request without
handling duplicate-turn risk. Keep the smooth audio worker and cold sleep
unchanged while narrowing the failure.

## Evidence

The existing hardware reports are: fw 36 briefly sounded much better; fw 37
regressed; fw 38 still stuttered live while Replay was perfect and BOOT cancel
worked. Replay working supports investigating delivery and live playback, but
does not exclude electrical or scheduling effects that occur only during a
live network exchange.

The laptop probe used macOS-generated speech asking for a short story about a
fox learning to share. Each request used the existing local device credential
and started a new History thread. It omitted the firmware-version header so
the laptop could not change the recorded installed firmware. Response-timer
settings were left unchanged. All three responses ended successfully.

| Run | Request → first complete AUDIO | Audio duration | Modeled supply gaps | Total empty time | Longest frame gap |
| --- | ---: | ---: | ---: | ---: | ---: |
| 1 | 3.034 s | 19.51 s | 0 | 0 ms | 830 ms |
| 2 | 2.781 s | 19.92 s | 1 | 35.66 ms | 453 ms |
| 3 | 1.969 s | 22.56 s | 1 | 47.33 ms | 681 ms |

The model begins continuous consumption at 32,000 bytes/s once at least
3,200 bytes are available, matching the firmware startup threshold. A short
reply starts on END. It counts empty time only when another AUDIO arrives;
waiting for END after the last PCM is not an audio dropout. Complete AUDIO
frames are timestamped after reading their payload, matching the firmware's
frame-level availability boundary.

This is an optimistic delivery-only model: unlimited receive storage, no ESP
Wi-Fi/TLS or task-scheduling costs, no 64 KiB receiver backpressure, and no DMA
behavior. It does **not** measure speaker output or physical underruns. Earlier
bursts can cover long frame gaps, explaining why 830 ms between frames did not
imply 830 ms of silence. These three samples are not enough to set a production
startup delay or rule out intermittent server/network stalls.

## Code findings and next decision

- Fw 36/38 received frames and wrote audio on the same task. A blocking speaker
  write prevented that task from reading more network data during the write.
  Fw 39 already separates reception from I2S feeding with one audio worker,
  keeps the screen frozen, and preserves the working cancel fixes.
- The server serializes AUDIO database mutations before the HTTP pump can
  deliver them. A 1,024-byte frame represents only 32 ms of sound. This is a
  possible throughput/jitter bottleneck, but the measured traces did not
  establish it as the cause of severe repeated stutter. Text deltas still
  bypass that mutation chain.
- The optional latency upload can block the next button response after
  playback; it does not run during the live stream. Track that responsiveness
  issue separately rather than attributing mid-answer stutter to it.
- No battery-power measurement was available. Preserve Wi-Fi-off light sleep,
  no idle heartbeat, and no display/IMU polling while asleep. These results
  provide no evidence that a larger battery is needed to solve stuttering.

Keep confirmed installed **39** unchanged, then compare several short and
long live replies with Replay, both already awake and after sleep. Keep the
response-timer setting constant and test BOOT cancel. If live stutter persists,
capture serial `utter stream` and `utter timing` lines for those turns. Interpret
queue-empty wait alongside high water/backpressure and I2S zero-write counts;
none alone is a measured audible underrun. No USB puck was attached to this
Mac during this investigation. James subsequently confirmed installed fw 39;
rotation remains unverified.

## Reproduce

See the root README's **Measure live audio delivery** section. The probe uses
only Python's standard library and never prints tokens/transcripts. Traces
store timestamps and byte counts; optional response WAV stays outside the repo.
Seven tests cover timing-model edge cases and fragmented/malformed input:

```sh
python3 -m unittest discover -s scripts/tests -v
```

Private local captures: `/tmp/pebble-stream-probe-1.json` through `-3.json`;
run 1 audio is `/tmp/pebble-stream-probe-1.wav`. These files do not follow a clone.

## Firmware 40: inspect retained diagnostics on the puck

James confirmed the normal screen and buttons after the USB tests. Since both
application and ROM reads remained silent, fw 40 exposes the existing stage
measurements on the initial **BOOT+PWR → fw** pane. A successful retry keeps the
last failure intact; sleep preserves it in RAM, restart clears it. Cancel is
not stored as a failure. The latest playback's queue wait/high-water/zero-write
counters are copied after its worker joins, separately from the retained error.
No new sampling, HTTP, NVS, or live drawing is introduced. Firmware 39's audio
worker, startup threshold, cancellation/TLS behavior, request timeouts, Replay,
and sleep behavior are preserved. This release collects evidence; it does not
claim to fix the request failures or first-word pause.

Fw 40 built successfully and was published to dev `industrious-peacock-158`.
Manifest HMAC and exact downloaded/local bytes were verified: 1,260,928 bytes,
SHA256 `d5dde2bfcf897c327bd8d52ebcfba6fedce73843dfeaabbd5f3be546537f0d41`.
TLS control-flow tests and ASan/UBSan ring-buffer tests passed. Source comparison
confirmed the audio worker, cancellation, Replay, Wi-Fi readiness/sleep, TLS,
and ring implementations unchanged. Round-screen text bounds were checked;
actual on-glass inspection and installation remain pending. The signed previous
fw 39 image is backed up privately in `/tmp/grok-pebble-ota-40/`.

## Latest follow-up after fw 40 release

James reports three questions with no issues. This is encouraging repeated
success, but fw 40 only added diagnostics, so it does not establish a causal
fix. The reply followed the fw40 installation instructions; the version was
not independently read over USB or explicitly repeated in this feedback.
No failure-stage readings were provided. Keep 40 unchanged and check behavior
after sleep and on a longer story. Battery endurance and longer-term
reliability remain unmeasured.

James subsequently confirmed that the requested post-sleep question and longer
story also worked without problems. These checks now have positive user
feedback. Keep fw 40 as the working baseline; do not add speculative fixes.
Battery endurance and longer-term reliability are still unmeasured. The last
reported idle setting was 15 minutes for testing; returning to the normal
5-minute preset was suggested for everyday use, but no setting change has been
confirmed or performed by the agent.
