import CoreBluetooth
import Foundation
import Observation

/// Keeps a linked puck within reach, so changes in the app land at once.
///
/// The puck runs Bluetooth only while it is awake and not talking. So the
/// connection request stays pending, iOS completes it whenever the puck turns
/// up, and anything waiting is delivered then. Linking happens once, in
/// `BluetoothWifiView`, with the code on the puck's screen. After that each
/// command is signed with the key it gave us; there is no Bluetooth bond.
/// All delegate calls arrive on the main queue.
@Observable
final class PebbleLink: NSObject {
    enum Status: Equatable {
        case notLinked
        case unavailable(String)
        /// Linked, and waiting for the puck to wake or come into range.
        case waiting
        case connected
        /// The puck no longer accepts our key, e.g. after a full reflash.
        case needsLinking
    }

    /// Delivered to the puck; the caller records it in Convex.
    enum Applied {
        case order(revision: Int)
        case forgot(String)
    }

    struct Pending: Codable, Equatable {
        struct Order: Codable, Equatable {
            var ssids: [String]
            var revision: Int
        }
        var brightness: Int?
        var volume: Int?
        var order: Order?
        var forgets: [String] = []
        /// Firmware 59 ribbon theme bytes. Firmware 58 refuses the command, which drops it.
        var theme: Data?
        /// Firmware 61 (#148) experimental idle TLS preconnect toggle.
        var idlePreconnect: Bool?

        var isEmpty: Bool { self == Pending() }
    }

    private struct Saved: Codable {
        let peripheral: UUID
        let key: Data
    }

    private(set) var status: Status = .notLinked
    private(set) var pending = Pending()
    /// Why the puck turned down the last change, for the screen that made it.
    private(set) var refusal: String?

    @ObservationIgnored var onApplied: ((_ pebbleId: String, Applied) async -> Void)?

    @ObservationIgnored private var central: CBCentralManager?
    @ObservationIgnored private var peripheral: CBPeripheral?
    @ObservationIgnored private var command: CBCharacteristic?
    @ObservationIgnored private var result: CBCharacteristic?
    @ObservationIgnored private var pebbleId: String?
    @ObservationIgnored private var saved: Saved?
    @ObservationIgnored private var nonce: Data?
    @ObservationIgnored private var inFlight: Operation?
    @ObservationIgnored private var proven = false
    @ObservationIgnored private var refusedKeys = 0
    @ObservationIgnored private var suspended = false
    @ObservationIgnored private var waitId = 0

    private enum Operation: Equatable {
        case hello
        case forget(String)
        case order(Pending.Order)
        case levels(brightness: Int?, volume: Int?)
        case theme(Data)
        case idlePreconnect(Bool)
    }

    private let serviceId = CBUUID(string: PebbleWifiProtocol.serviceUUID)
    private let commandId = CBUUID(string: PebbleWifiProtocol.commandUUID)
    private let resultId = CBUUID(string: PebbleWifiProtocol.resultUUID)

    /// The pebble picked in the app. Bluetooth permission is only asked for
    /// once a pebble has been linked.
    func use(pebbleId: String?) {
        guard pebbleId != self.pebbleId else { return }
        disconnect()
        self.pebbleId = pebbleId
        load()
        connectIfPossible()
    }

    /// Called once the screen code has been entered and the puck gave us a key.
    func store(pebbleId: String, peripheral: UUID, key: Data) {
        let value = Saved(peripheral: peripheral, key: key)
        guard let data = try? JSONEncoder().encode(value) else { return }
        Keychain.write(data.base64EncodedString(), for: Self.keychainAccount(pebbleId))
        guard pebbleId == self.pebbleId else { return }
        load()
    }

    /// `BluetoothWifiView` needs the puck to itself while it pairs.
    func suspend() {
        suspended = true
        disconnect()
    }

    func resume() {
        suspended = false
        connectIfPossible()
    }

    func send(brightness: Int? = nil, volume: Int? = nil) {
        guard saved != nil else { return }  // The next spoken reply carries these anyway.
        if let brightness { pending.brightness = brightness }
        if let volume { pending.volume = volume }
        changed()
    }

    func send(order ssids: [String], revision: Int) {
        guard saved != nil else { return }  // Falls back to the puck's firmware check.
        pending.order = Pending.Order(ssids: ssids, revision: revision)
        changed()
    }

    func send(theme: Data) {
        guard saved != nil else { return }  // The next spoken reply carries it anyway.
        pending.theme = theme
        changed()
    }

    func send(idlePreconnect: Bool) {
        guard saved != nil else { return }  // The next spoken reply carries it via META `ipc`.
        pending.idlePreconnect = idlePreconnect
        changed()
    }

    func forget(ssid: String) {
        guard saved != nil, !pending.forgets.contains(ssid) else { return }
        refusal = nil
        pending.forgets.append(ssid)
        changed()
    }

    private func changed() {
        persist()
        sendNext()
    }

    // MARK: Storage

    private static func keychainAccount(_ id: String) -> String { "pebble-link-\(id)" }
    private static func pendingKey(_ id: String) -> String { "pebble-link-pending-\(id)" }

    private func load() {
        saved = nil
        pending = Pending()
        refusedKeys = 0
        guard let pebbleId else {
            status = .notLinked
            return
        }
        if let text = Keychain.read(Self.keychainAccount(pebbleId)), let data = Data(base64Encoded: text) {
            saved = try? JSONDecoder().decode(Saved.self, from: data)
        }
        if let data = UserDefaults.standard.data(forKey: Self.pendingKey(pebbleId)),
           let value = try? JSONDecoder().decode(Pending.self, from: data) {
            pending = value
        }
        status = saved == nil ? .notLinked : .waiting
    }

    private func persist() {
        guard let pebbleId else { return }
        UserDefaults.standard.set(try? JSONEncoder().encode(pending), forKey: Self.pendingKey(pebbleId))
    }

    // MARK: Connection

    private func connectIfPossible() {
        // Retrying a key the puck refused would loop; linking again clears this.
        guard saved != nil, !suspended, status != .needsLinking else { return }
        guard let central else {
            central = CBCentralManager(delegate: self, queue: nil)
            return
        }
        guard central.state == .poweredOn, let saved, peripheral == nil else { return }
        guard let target = central.retrievePeripherals(withIdentifiers: [saved.peripheral]).first else {
            status = .needsLinking
            return
        }
        status = .waiting
        peripheral = target
        target.delegate = self
        central.connect(target)  // No timeout: completes when the puck next advertises.
    }

    private func disconnect() {
        waitId += 1
        if let peripheral {
            peripheral.delegate = nil
            central?.cancelPeripheralConnection(peripheral)
        }
        reset()
    }

    private func reset() {
        peripheral = nil
        command = nil
        result = nil
        nonce = nil
        inFlight = nil
        proven = false
    }

    /// Drop a link that stopped answering and let iOS find the puck again.
    private func restart() {
        disconnect()
        connectIfPossible()
    }

    // MARK: Commands

    private func nextOperation() -> Operation? {
        if !proven { return .hello }
        if let ssid = pending.forgets.first { return .forget(ssid) }
        if let order = pending.order { return .order(order) }
        if pending.brightness != nil || pending.volume != nil {
            return .levels(brightness: pending.brightness, volume: pending.volume)
        }
        if let theme = pending.theme { return .theme(theme) }
        if let idlePreconnect = pending.idlePreconnect { return .idlePreconnect(idlePreconnect) }
        return nil
    }

    private func sendNext() {
        guard inFlight == nil, let peripheral, let command, let nonce, let saved,
              let operation = nextOperation() else { return }
        let message: Data
        switch operation {
        case .hello:
            message = PebbleWifiProtocol.signed(.hello, key: saved.key, nonce: nonce)
        case .levels(let brightness, let volume):
            message = PebbleWifiProtocol.signed(
                .levels, body: PebbleWifiProtocol.levels(brightness: brightness, volume: volume),
                key: saved.key, nonce: nonce
            )
        case .order(let order):
            guard let body = PebbleWifiProtocol.order(ssids: order.ssids, revision: order.revision) else {
                pending.order = nil
                changed()
                return
            }
            message = PebbleWifiProtocol.signed(.order, body: body, key: saved.key, nonce: nonce)
        case .forget(let ssid):
            guard let body = PebbleWifiProtocol.forget(ssid: ssid) else {
                pending.forgets.removeAll { $0 == ssid }
                changed()
                return
            }
            message = PebbleWifiProtocol.signed(.forget, body: body, key: saved.key, nonce: nonce)
        case .theme(let body):
            message = PebbleWifiProtocol.signed(.theme, body: body, key: saved.key, nonce: nonce)
        case .idlePreconnect(let enabled):
            message = PebbleWifiProtocol.signed(
                .idlePreconnect, body: PebbleWifiProtocol.idlePreconnect(enabled),
                key: saved.key, nonce: nonce
            )
        }
        inFlight = operation
        self.nonce = nil  // Good for one command; the result brings the next.
        for chunk in PebbleWifiProtocol.chunks(message) {
            peripheral.writeValue(chunk, for: command, type: .withResponse)
        }
        wait()
    }

    /// CoreBluetooth has no timeout of its own for a result that never comes.
    private func wait() {
        waitId += 1
        let id = waitId
        DispatchQueue.main.asyncAfter(deadline: .now() + 8) { [weak self] in
            guard let self, self.waitId == id else { return }
            self.restart()
        }
    }

    private func finish(_ update: PebbleCommandResult) {
        waitId += 1
        nonce = update.nonce
        let operation = inFlight
        inFlight = nil
        switch update.outcome {
        case .badAuth:
            // A second phone may have used the nonce first, so try once more.
            refusedKeys += 1
            if refusedKeys >= 3 {
                status = .needsLinking
                return
            }
        case .ok:
            refusedKeys = 0
            complete(operation)
        case .lastNetwork:
            refusal = "The pebble needs at least one network, so it kept this one."
            drop(operation)
        case .bad:
            drop(operation)
        }
        sendNext()
    }

    private func complete(_ operation: Operation?) {
        guard let operation else { return }
        switch operation {
        case .hello:
            proven = true
            status = .connected
        case .forget(let ssid):
            report(.forgot(ssid))
        case .order(let order):
            report(.order(revision: order.revision))
        case .levels, .theme, .idlePreconnect:
            break
        }
        drop(operation)
    }

    private func report(_ applied: Applied) {
        guard let pebbleId, let onApplied else { return }
        Task { await onApplied(pebbleId, applied) }
    }

    /// Clear what was sent, keeping anything changed while it was on its way.
    private func drop(_ operation: Operation?) {
        switch operation {
        case .forget(let ssid):
            pending.forgets.removeAll { $0 == ssid }
        case .order(let order):
            if pending.order == order { pending.order = nil }
        case .levels(let brightness, let volume):
            if pending.brightness == brightness { pending.brightness = nil }
            if pending.volume == volume { pending.volume = nil }
        case .theme(let theme):
            if pending.theme == theme { pending.theme = nil }
        case .idlePreconnect(let enabled):
            if pending.idlePreconnect == enabled { pending.idlePreconnect = nil }
        case .hello, .none:
            return
        }
        persist()
    }
}

extension PebbleLink: CBCentralManagerDelegate {
    func centralManagerDidUpdateState(_ central: CBCentralManager) {
        switch central.state {
        case .poweredOn:
            connectIfPossible()
        case .poweredOff:
            reset()
            if saved != nil { status = .unavailable("Turn on Bluetooth to reach the pebble.") }
        case .unauthorized:
            reset()
            if saved != nil {
                status = .unavailable("Allow Bluetooth for AI Pebble in Settings → Privacy & Security → Bluetooth.")
            }
        default:
            break
        }
    }

    func centralManager(_ central: CBCentralManager, didConnect peripheral: CBPeripheral) {
        peripheral.discoverServices([serviceId])
        wait()
    }

    func centralManager(_ central: CBCentralManager, didFailToConnect peripheral: CBPeripheral, error: Error?) {
        guard peripheral.identifier == self.peripheral?.identifier else { return }
        restart()
    }

    /// Routine: the puck drops Bluetooth for every question and every sleep.
    func centralManager(
        _ central: CBCentralManager,
        didDisconnectPeripheral peripheral: CBPeripheral,
        error: Error?
    ) {
        guard peripheral.identifier == self.peripheral?.identifier else { return }
        waitId += 1
        reset()
        if status == .connected { status = .waiting }
        connectIfPossible()
    }
}

extension PebbleLink: CBPeripheralDelegate {
    func peripheral(_ peripheral: CBPeripheral, didDiscoverServices error: Error?) {
        guard let service = peripheral.services?.first(where: { $0.uuid == serviceId }) else {
            restart()
            return
        }
        peripheral.discoverCharacteristics([commandId, resultId], for: service)
    }

    func peripheral(_ peripheral: CBPeripheral, didDiscoverCharacteristicsFor service: CBService, error: Error?) {
        command = service.characteristics?.first { $0.uuid == commandId }
        result = service.characteristics?.first { $0.uuid == resultId }
        guard let result, command != nil else {
            status = .needsLinking  // Firmware before 58.
            return
        }
        peripheral.setNotifyValue(true, for: result)
    }

    func peripheral(
        _ peripheral: CBPeripheral,
        didUpdateNotificationStateFor characteristic: CBCharacteristic,
        error: Error?
    ) {
        guard characteristic.uuid == resultId else { return }
        peripheral.readValue(for: characteristic)  // The current nonce.
    }

    func peripheral(_ peripheral: CBPeripheral, didUpdateValueFor characteristic: CBCharacteristic, error: Error?) {
        guard error == nil, characteristic.uuid == resultId, let value = characteristic.value,
              let update = PebbleWifiProtocol.result(value) else { return }
        if inFlight == nil {
            waitId += 1
            nonce = update.nonce
            sendNext()
        } else {
            finish(update)
        }
    }
}
