# Live response investigation — September 6, 2026

The root cause of severe repeated puck stutter is still unconfirmed. Three
laptop requests found mild intermittent delivery starvation, but did not
reproduce the severe device behavior. Firmware 39 is already published and
now has its first clean hardware result: James confirmed 39 is installed and
reported no stutter on his latest live retry. This supports the audio-worker
approach but does not yet establish repeatability or response speed. No new firmware or backend deployment
was made for this investigation.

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
