import CryptoKit
import Foundation

/// Wire format for talking to the puck over Bluetooth. Keep in step
/// with `pebble/include/ble_wifi_protocol.h`; both sides test the same bytes.
enum PebbleWifiProtocol {
    static let serviceUUID = "7A1F0C10-5B2E-4F6A-9D3E-2C8A6E1B7D01"
    static let credentialsUUID = "7A1F0C10-5B2E-4F6A-9D3E-2C8A6E1B7D02"
    static let statusUUID = "7A1F0C10-5B2E-4F6A-9D3E-2C8A6E1B7D03"
    static let commandUUID = "7A1F0C10-5B2E-4F6A-9D3E-2C8A6E1B7D04"
    static let resultUUID = "7A1F0C10-5B2E-4F6A-9D3E-2C8A6E1B7D05"
    static let linkKeyUUID = "7A1F0C10-5B2E-4F6A-9D3E-2C8A6E1B7D06"
    static let keyBytes = 32
    private static let version: UInt8 = 1
    private static let nonceBytes = 16
    private static let maxChunk = 120
    private static let keepLevel: UInt8 = 0xFF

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

    // MARK: Signed commands (firmware 58)

    /// `[version][command][body][HMAC]`. The puck hands out a new nonce with
    /// every result, so a recorded command can't be sent again.
    static func signed(_ command: PebbleCommand, body: Data = Data(), key: Data, nonce: Data) -> Data {
        var message = Data([version, command.rawValue])
        message.append(body)
        var input = Data("pebble-phone-v1".utf8)
        input.append(nonce)
        input.append(message)
        message.append(contentsOf: HMAC<SHA256>.authenticationCode(for: input, using: SymmetricKey(data: key)))
        return message
    }

    /// `[index][count][bytes]`, small enough for one Bluetooth write each.
    static func chunks(_ message: Data) -> [Data] {
        let bytes = [UInt8](message)
        let count = (bytes.count + maxChunk - 1) / maxChunk
        return (0..<count).map { index in
            let start = index * maxChunk
            return Data([UInt8(index), UInt8(count)] + bytes[start..<min(start + maxChunk, bytes.count)])
        }
    }

    static func levels(brightness: Int?, volume: Int?) -> Data {
        Data([brightness.map(UInt8.init) ?? keepLevel, volume.map(UInt8.init) ?? keepLevel])
    }

    /// `[1][u32 revision][count]([length][name])*`, the same bytes Convex signs.
    static func order(ssids: [String], revision: Int) -> Data? {
        guard (1...0x7FFF_FFFF).contains(revision), ssids.count <= 16,
              ssids.allSatisfy({ (1...32).contains($0.utf8.count) }) else { return nil }
        let value = UInt32(revision)
        var data = Data([1, UInt8(value >> 24), UInt8(value >> 16 & 0xFF), UInt8(value >> 8 & 0xFF), UInt8(value & 0xFF)])
        data.append(UInt8(ssids.count))
        for ssid in ssids {
            data.append(UInt8(ssid.utf8.count))
            data.append(contentsOf: ssid.utf8)
        }
        return data
    }

    /// Firmware 59 ribbon theme: `[1][count 2...6][rgb × count][7 values 0...100]`,
    /// the same bytes as `pebble_ribbon::decode`, the gallery's `encode()` and
    /// Convex `settings.ribbonTheme` (base64). Colours are `#rrggbb`.
    static func theme(colors: [String], values: [Int]) -> Data? {
        guard (2...6).contains(colors.count), values.count == 7, values.allSatisfy({ (0...100).contains($0) })
        else { return nil }
        var data = Data([1, UInt8(colors.count)])
        for hex in colors {
            guard hex.count == 7, hex.first == "#", let v = UInt32(hex.dropFirst(), radix: 16) else { return nil }
            data.append(contentsOf: [UInt8(v >> 16 & 0xFF), UInt8(v >> 8 & 0xFF), UInt8(v & 0xFF)])
        }
        data.append(contentsOf: values.map(UInt8.init))
        return data
    }

    /// `[length][name]`
    static func forget(ssid: String) -> Data? {
        guard (1...32).contains(ssid.utf8.count), hasNoControlBytes(ssid) else { return nil }
        return Data([UInt8(ssid.utf8.count)] + Array(ssid.utf8))
    }

    /// Firmware 61 (#148): `[0|1]` experimental always-on idle TLS preconnect.
    static func idlePreconnect(_ enabled: Bool) -> Data {
        Data([enabled ? 1 : 0])
    }

    /// `[version][command][result][next nonce]`
    static func result(_ data: Data) -> PebbleCommandResult? {
        let bytes = [UInt8](data)
        guard bytes.count == 3 + nonceBytes, bytes[0] == version,
              let command = PebbleCommand(rawValue: bytes[1]),
              let result = PebbleCommandResult.Outcome(rawValue: bytes[2]) else { return nil }
        return PebbleCommandResult(command: command, outcome: result, nonce: Data(bytes[3...]))
    }
}

enum PebbleCommand: UInt8 {
    case hello = 0, levels, order, forget, theme, idlePreconnect
}

struct PebbleCommandResult: Equatable {
    enum Outcome: UInt8 {
        case ok = 0, badAuth, bad, lastNetwork
    }

    let command: PebbleCommand
    let outcome: Outcome
    let nonce: Data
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
