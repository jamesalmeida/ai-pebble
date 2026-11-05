import CoreBluetooth
import Foundation
import Observation

/// Finds a puck showing its Bluetooth page, links this phone to it, and can
/// send it one network.
///
/// Reading the status characteristic needs an authenticated link, so iOS asks
/// for the code on the puck's screen. There is no bond: every session pairs
/// again with a fresh code. The paired link also hands over the key that
/// `PebbleLink` signs with from then on. All delegate calls arrive on the main
/// queue.
@Observable
final class PebbleBluetooth: NSObject {
    struct Found: Identifiable, Equatable {
        let id: UUID
        let name: String
    }

    enum Phase: Equatable {
        case idle
        case unavailable(String)
        case scanning
        case connecting(String)
        case pairing
        case ready
        case linked
        case sending
        case joining(String)
        case connected(String)
        case saved(stayingOn: String)
        case failed(String)
    }

    private(set) var phase: Phase = .idle
    private(set) var found: [Found] = []
    /// Why the last send did not finish; the form stays up to correct it.
    private(set) var sendError: String?

    @ObservationIgnored private var central: CBCentralManager?
    @ObservationIgnored private var peripherals: [UUID: CBPeripheral] = [:]
    @ObservationIgnored private var peripheral: CBPeripheral?
    @ObservationIgnored private var credentials: CBCharacteristic?
    @ObservationIgnored private var status: CBCharacteristic?
    @ObservationIgnored private var linkKey: CBCharacteristic?
    @ObservationIgnored private var paired = false
    @ObservationIgnored private var waitId = 0
    /// Linking only: stop as soon as the key arrives instead of asking for a network.
    @ObservationIgnored var linkOnly = false
    /// Firmware 57 has no key to give, so this may never be called.
    @ObservationIgnored var onLinked: ((_ peripheral: UUID, _ key: Data) -> Void)?

    private let serviceId = CBUUID(string: PebbleWifiProtocol.serviceUUID)
    private let credentialsId = CBUUID(string: PebbleWifiProtocol.credentialsUUID)
    private let statusId = CBUUID(string: PebbleWifiProtocol.statusUUID)
    private let linkKeyId = CBUUID(string: PebbleWifiProtocol.linkKeyUUID)

    func start() {
        if central == nil {
            central = CBCentralManager(delegate: self, queue: nil)
        } else {
            scan()
        }
    }

    func stop() {
        waitId += 1
        central?.stopScan()
        if let peripheral { central?.cancelPeripheralConnection(peripheral) }
        reset()
        phase = .idle
    }

    func scan() {
        guard let central, central.state == .poweredOn else { return }
        reset()
        phase = .scanning
        central.scanForPeripherals(withServices: [serviceId])
    }

    func connect(_ device: Found) {
        guard let target = peripherals[device.id] else { return }
        central?.stopScan()
        peripheral = target
        target.delegate = self
        phase = .connecting(device.name)
        central?.connect(target)
        wait(seconds: 15, message: "Couldn't reach the pebble. Move closer and try again.")
    }

    func send(ssid: String, password: String) {
        guard let peripheral, let credentials,
              let data = PebbleWifiProtocol.credentials(ssid: ssid, password: password) else { return }
        sendError = nil
        phase = .sending
        peripheral.writeValue(data, for: credentials, type: .withResponse)
        wait(seconds: 15, message: "The pebble didn't answer. Check its screen and try again.")
    }

    private func reset() {
        peripheral?.delegate = nil
        peripheral = nil
        credentials = nil
        status = nil
        linkKey = nil
        paired = false
        sendError = nil
        found = []
        peripherals = [:]
    }

    private func fail(_ message: String) {
        waitId += 1
        if let peripheral { central?.cancelPeripheralConnection(peripheral) }
        phase = .failed(message)
    }

    /// CoreBluetooth has no timeouts of its own for these steps.
    private func wait(seconds: Double, message: String) {
        waitId += 1
        let id = waitId
        DispatchQueue.main.asyncAfter(deadline: .now() + seconds) { [weak self] in
            guard let self, self.waitId == id else { return }
            self.fail(message)
        }
    }

    private func apply(_ update: PebbleWifiStatus) {
        waitId += 1
        switch update.state {
        case .ready:
            break
        case .joining:
            phase = .joining(update.ssid)
            wait(seconds: 30, message: "The pebble saved the network but didn't say whether it joined. Check its screen.")
        case .connected:
            phase = .connected(update.ssid)
        case .saved:
            phase = .saved(stayingOn: update.ssid)
        case .joinFailed:
            phase = .ready
            switch update.reason {
            case .notFound:
                sendError = "The pebble can't see \(update.ssid). Check the name, and for an iPhone hotspot turn on Maximize Compatibility and keep the Personal Hotspot screen open."
            case .password:
                sendError = "\(update.ssid) refused the password. Check it and send again."
            case .none, .other:
                sendError = "The pebble saved \(update.ssid) but couldn't join it. Send it again to retry."
            }
        case .rejected:
            phase = .ready
            sendError = "The pebble couldn't use that name or password."
        case .full:
            phase = .ready
            sendError = "The pebble's Wi-Fi list is full. Remove a network first."
        }
    }
}

extension PebbleBluetooth: CBCentralManagerDelegate {
    func centralManagerDidUpdateState(_ central: CBCentralManager) {
        switch central.state {
        case .poweredOn:
            if case .connected = phase { return }
            if case .saved = phase { return }
            if case .linked = phase { return }
            scan()
        case .poweredOff:
            reset()
            phase = .unavailable("Turn on Bluetooth to reach the pebble.")
        case .unauthorized:
            phase = .unavailable("Allow Bluetooth for AI Pebble in Settings → Privacy & Security → Bluetooth.")
        case .unsupported:
            phase = .unavailable("This device doesn't support Bluetooth LE.")
        default:
            break
        }
    }

    func centralManager(
        _ central: CBCentralManager,
        didDiscover peripheral: CBPeripheral,
        advertisementData: [String: Any],
        rssi RSSI: NSNumber
    ) {
        peripherals[peripheral.identifier] = peripheral
        guard !found.contains(where: { $0.id == peripheral.identifier }) else { return }
        let name = advertisementData[CBAdvertisementDataLocalNameKey] as? String ?? peripheral.name
        found.append(Found(id: peripheral.identifier, name: name ?? "AI Pebble"))
    }

    func centralManager(_ central: CBCentralManager, didConnect peripheral: CBPeripheral) {
        peripheral.discoverServices([serviceId])
    }

    func centralManager(_ central: CBCentralManager, didFailToConnect peripheral: CBPeripheral, error: Error?) {
        fail("Couldn't reach the pebble. Move closer and try again.")
    }

    func centralManager(
        _ central: CBCentralManager,
        didDisconnectPeripheral peripheral: CBPeripheral,
        error: Error?
    ) {
        guard peripheral.identifier == self.peripheral?.identifier else { return }
        switch phase {
        case .connected, .saved, .linked, .failed, .idle:
            break  // The puck closes the page itself once it's done.
        default:
            waitId += 1
            phase = .failed("The pebble disconnected. Open its Bluetooth page and try again.")
        }
    }
}

extension PebbleBluetooth: CBPeripheralDelegate {
    func peripheral(_ peripheral: CBPeripheral, didDiscoverServices error: Error?) {
        guard error == nil, let service = peripheral.services?.first(where: { $0.uuid == serviceId }) else {
            fail("This pebble doesn't support adding Wi-Fi.")
            return
        }
        peripheral.discoverCharacteristics([credentialsId, statusId, linkKeyId], for: service)
    }

    func peripheral(_ peripheral: CBPeripheral, didDiscoverCharacteristicsFor service: CBService, error: Error?) {
        credentials = service.characteristics?.first { $0.uuid == credentialsId }
        status = service.characteristics?.first { $0.uuid == statusId }
        linkKey = service.characteristics?.first { $0.uuid == linkKeyId }
        guard error == nil, credentials != nil, let status else {
            fail("This pebble doesn't support adding Wi-Fi.")
            return
        }
        // No timeout here: iOS is waiting for someone to type the code.
        waitId += 1
        phase = .pairing
        peripheral.readValue(for: status)
    }

    func peripheral(_ peripheral: CBPeripheral, didUpdateValueFor characteristic: CBCharacteristic, error: Error?) {
        if characteristic.uuid == linkKeyId {
            finishLinking(characteristic.value, error: error)
            return
        }
        guard characteristic.uuid == statusId else { return }
        if error != nil {
            if !paired { fail("Pairing didn't finish. The pebble shows a new code; try again with that one.") }
            return
        }
        if !paired {
            paired = true
            peripheral.setNotifyValue(true, for: characteristic)
            if let linkKey {
                peripheral.readValue(for: linkKey)
            } else if linkOnly {
                fail("Update the pebble to firmware 58 or later first.")
            }
            if !linkOnly { phase = .ready }
            return
        }
        if let value = characteristic.value, let update = PebbleWifiProtocol.status(value) {
            apply(update)
        }
    }

    private func finishLinking(_ value: Data?, error: Error?) {
        guard error == nil, let value, value.count == PebbleWifiProtocol.keyBytes, let peripheral else {
            if linkOnly { fail("The pebble didn't finish linking. Open its Bluetooth page and try again.") }
            return
        }
        onLinked?(peripheral.identifier, value)
        guard linkOnly else { return }
        phase = .linked
        central?.cancelPeripheralConnection(peripheral)
    }

    func peripheral(_ peripheral: CBPeripheral, didWriteValueFor characteristic: CBCharacteristic, error: Error?) {
        guard error != nil else { return }
        waitId += 1
        phase = .ready
        sendError = "Couldn't send that to the pebble. Try again."
    }
}
