// swiftc ios/AIPebble/Services/UtterStream.swift ios/scripts/utter-stream-check/main.swift -o /tmp/utter-stream-check && /tmp/utter-stream-check
// Checks the app's reader for the /v1/utter frame format against the bytes
// web/convex/utterStream.ts writes, fed in every possible chunk size.
import Foundation

func check(_ condition: Bool, _ message: String) {
    if !condition { print("FAILED: \(message)"); exit(1) }
}

func frame(_ type: UInt8, _ payload: [UInt8]) -> [UInt8] {
    let n = UInt32(payload.count)
    return [type, UInt8(n >> 24), UInt8(n >> 16 & 0xFF), UInt8(n >> 8 & 0xFF), UInt8(n & 0xFF)] + payload
}

let meta = Array(#"{"v":1,"sampleRate":16000,"channels":1,"encoding":"pcm_s16le","brt":70,"vol":80}"#.utf8)
let audio = (0..<4096).map { UInt8($0 % 251) }
let delta = Array("Two + two = 4.".utf8)
let end = Array(#"{"reply":"Two + two = 4.","transcript":"what is two plus two","ok":true}"#.utf8)
let stream = frame(1, meta) + frame(3, delta) + frame(4, audio) + frame(4, []) + frame(5, end)
let expected = [
    UtterFrame(type: 1, payload: Data(meta)), UtterFrame(type: 3, payload: Data(delta)),
    UtterFrame(type: 4, payload: Data(audio)), UtterFrame(type: 4, payload: Data()),
    UtterFrame(type: 5, payload: Data(end)),
]

for size in [1, 2, 3, 4, 5, 6, 7, 64, 1000, 4100, stream.count] {
    var parser = UtterFrameParser()
    var got: [UtterFrame] = []
    var i = 0
    while i < stream.count {
        got += try! parser.push(Data(stream[i..<min(stream.count, i + size)]))
        i += size
    }
    check(got == expected, "chunk size \(size)")
}

// A partial frame waits for the rest instead of guessing.
var partial = UtterFrameParser()
check(try! partial.push(Data(frame(6, Array("oops".utf8)).prefix(7))).isEmpty, "partial frame held back")
check(try! partial.push(Data("ps".utf8)) == [UtterFrame(type: 6, payload: Data("oops".utf8))], "partial frame completes")

// A length no real frame has means the body isn't this format.
var bogus = UtterFrameParser()
do {
    _ = try bogus.push(Data([4, 0x10, 0, 0, 0]))
    check(false, "oversized frame rejected")
} catch {}

// Long streams don't grow the buffer forever.
var long = UtterFrameParser()
var count = 0
for _ in 0..<500 { count += try! long.push(Data(frame(4, audio))).count }
check(count == 500, "500 audio frames")

// WAV header the server's toPcmWav/pcmFromWav reads.
let wav = WavFile.pcm16(Data([1, 0, 2, 0]))
check(wav.count == 48, "wav size")
check(wav.prefix(4) == Data("RIFF".utf8) && wav[8..<12] == Data("WAVE".utf8), "wav magic")
check(wav[24..<28] == Data([0x80, 0x3E, 0, 0]), "16 kHz")
check(wav[34..<36] == Data([16, 0]), "16-bit")
check(wav[40..<44] == Data([4, 0, 0, 0]) && wav.suffix(4) == Data([1, 0, 2, 0]), "data chunk")
print("utter stream check passed")
