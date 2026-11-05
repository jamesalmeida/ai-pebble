import Foundation

/// Wire format for adding a network to the puck over Bluetooth. Keep in step
/// with `pebble/include/ble_wifi_protocol.h`; both sides test the same bytes.
enum PebbleWifiProtocol {
    static let serviceUUID = "7A1F0C10-5B2E-4F6A-9D3E-2C8A6E1B7D01"
    static let credentialsUUID = "7A1F0C10-5B2E-4F6A-9D3E-2C8A6E1B7D02"
    static let statusUUID = "7A1F0C10-5B2E-4F6A-9D3E-2C8A6E1B7D03"
    private static let version: UInt8 = 1

    static func isValidName(_ ssid: String) -> Bool {
        (2...32).contains(ssid.utf8.count) && hasNoControlBytes(ssid)
    }

    /// Empty is an open network; WPA needs 8 to 63 bytes.
    static func isValidPassword(_ password: String) -> Bool {
        (password.isEmpty || (8...63).contains(password.utf8.count)) && hasNoControlBytes(password)
    }

    private static func hasNoControlBytes(_ text: String) -> Bool {
        text.utf8.allSatisfy { $0 >= 0x20 && $0 != 0x7F }
    }

    /// `[version][ssidLen][ssid][passLen][pass]`
    static func credentials(ssid: String, password: String) -> Data? {
        guard isValidName(ssid), isValidPassword(password) else { return nil }
        var data = Data([version, UInt8(ssid.utf8.count)])
        data.append(contentsOf: ssid.utf8)
        data.append(UInt8(password.utf8.count))
        data.append(contentsOf: password.utf8)
        return data
    }

    /// `[version][state][reason][ssidLen][ssid]`
    static func status(_ data: Data) -> PebbleWifiStatus? {
        let bytes = [UInt8](data)
        guard bytes.count >= 4, bytes[0] == version,
              let state = PebbleWifiStatus.State(rawValue: bytes[1]),
              bytes.count == 4 + Int(bytes[3]) else { return nil }
        return PebbleWifiStatus(
            state: state,
            reason: PebbleWifiStatus.Reason(rawValue: bytes[2]) ?? .other,
            ssid: String(decoding: bytes[4...], as: UTF8.self)
        )
    }
}

struct PebbleWifiStatus: Equatable {
    enum State: UInt8 {
        case ready = 1, joining, connected, saved, joinFailed, rejected, full
    }
    enum Reason: UInt8 {
        case none = 0, notFound, password, other
    }

    let state: State
    let reason: Reason
    /// The network joined or being tried; for `.saved`, the one the puck stays on.
    let ssid: String
}
