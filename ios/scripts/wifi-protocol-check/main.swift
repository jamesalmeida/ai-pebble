// swiftc ios/AIPebble/Services/PebbleWifiProtocol.swift ios/scripts/wifi-protocol-check/main.swift -o /tmp/wifi-protocol-check && /tmp/wifi-protocol-check
import Foundation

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
print("Wi-Fi protocol: golden bytes and bounds passed")
