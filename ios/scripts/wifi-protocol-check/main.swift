// swiftc ios/AIPebble/Services/PebbleWifiProtocol.swift ios/scripts/wifi-protocol-check/main.swift -o /tmp/wifi-protocol-check && /tmp/wifi-protocol-check
import Foundation

let goldenHelloMac = "9d60edb2774a0cb96891a6f2826bae089c4eacb7c1349a00a5e152eb2cbc7d9e"

func check(_ condition: Bool, _ message: String) {
    if !condition { print("FAILED: \(message)"); exit(1) }
}

// Golden bytes shared with pebble/tests/ble_wifi_protocol_test.cpp.
let golden = Data([1, 5] + Array("Phone".utf8) + [8] + Array("secret12".utf8))
check(PebbleWifiProtocol.credentials(ssid: "Phone", password: "secret12") == golden, "golden credentials")
check(PebbleWifiProtocol.credentials(ssid: "Open", password: "") == Data([1, 4] + Array("Open".utf8) + [0]), "open network")
check(PebbleWifiProtocol.credentials(ssid: "A", password: "password") == nil, "short name")
check(PebbleWifiProtocol.credentials(ssid: String(repeating: "a", count: 33), password: "password") == nil, "long name")
check(PebbleWifiProtocol.credentials(ssid: String(repeating: "é", count: 17), password: "password") == nil, "name limit is bytes")
check(PebbleWifiProtocol.credentials(ssid: "Phone", password: "short") == nil, "short password")
check(PebbleWifiProtocol.credentials(ssid: "Phone", password: String(repeating: "b", count: 64)) == nil, "long password")
check(PebbleWifiProtocol.credentials(ssid: "Ph\tone", password: "password") == nil, "control byte")
check(PebbleWifiProtocol.credentials(ssid: "James’s iPhone", password: "password") != nil, "curly apostrophe")

let status = PebbleWifiProtocol.status(Data([1, 3, 0, 5] + Array("Phone".utf8)))
check(status == PebbleWifiStatus(state: .connected, reason: .none, ssid: "Phone"), "golden status")
check(PebbleWifiProtocol.status(Data([1, 1, 0, 0]))?.state == .ready, "ready")
check(PebbleWifiProtocol.status(Data([1, 5, 2, 0]))?.reason == .password, "reason")
check(PebbleWifiProtocol.status(Data([2, 1, 0, 0])) == nil, "version")
check(PebbleWifiProtocol.status(Data([1, 9, 0, 0])) == nil, "unknown state")
check(PebbleWifiProtocol.status(Data([1, 3, 0, 5, 65])) == nil, "truncated")
check(PebbleWifiProtocol.status(Data()) == nil, "empty")
// Firmware 58 commands.
let key = Data(repeating: 0x11, count: 32)
let nonce = Data(repeating: 0x22, count: 16)
let hello = PebbleWifiProtocol.signed(.hello, key: key, nonce: nonce)
// HMAC-SHA256 computed independently with Python's hmac module.
check(hello.map { String(format: "%02x", $0) }.joined() == "0100" + goldenHelloMac, "golden hello")
check(PebbleWifiProtocol.levels(brightness: 50, volume: nil) == Data([50, 0xFF]), "levels keep")
check(PebbleWifiProtocol.order(ssids: ["Home", "Phone"], revision: 258)
      == Data([1, 0, 0, 1, 2, 2, 4] + Array("Home".utf8) + [5] + Array("Phone".utf8)), "golden order")
check(PebbleWifiProtocol.order(ssids: ["Home"], revision: 0) == nil, "revision 0")
check(PebbleWifiProtocol.order(ssids: [String(repeating: "a", count: 33)], revision: 1) == nil, "long name")
check(PebbleWifiProtocol.forget(ssid: "Phone") == Data([5] + Array("Phone".utf8)), "golden forget")
check(PebbleWifiProtocol.forget(ssid: "") == nil, "empty forget")

let names = (0..<16).map { String(format: "%032d", $0) }
let full = PebbleWifiProtocol.signed(.order, body: PebbleWifiProtocol.order(ssids: names, revision: 1)!, key: key, nonce: nonce)
let pieces = PebbleWifiProtocol.chunks(full)
check(pieces.count <= 5 && pieces.allSatisfy { $0.count <= 122 }, "largest order fits in its chunks")
check(pieces.reduce(Data()) { $0 + $1.dropFirst(2) } == full, "chunks join back")
check(pieces.enumerated().allSatisfy { Int($1[$1.startIndex]) == $0 && Int($1[$1.startIndex + 1]) == pieces.count }, "chunk headers")

let result = PebbleWifiProtocol.result(Data([1, 3, 3] + [UInt8](repeating: 7, count: 16)))
check(result == PebbleCommandResult(command: .forget, outcome: .lastNetwork, nonce: Data(repeating: 7, count: 16)), "golden result")
check(PebbleWifiProtocol.result(Data([1, 3, 3])) == nil, "short result")
check(PebbleWifiProtocol.result(Data([1, 9, 0] + [UInt8](repeating: 7, count: 16))) == nil, "unknown command")
print("Wi-Fi protocol: golden bytes and bounds passed")
