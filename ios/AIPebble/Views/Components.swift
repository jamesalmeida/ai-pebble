import SwiftUI

/// Text field that saves on Return or when focus leaves, and follows the
/// live server value while it isn't being edited (so a change made on the
/// web desk shows up here immediately).
struct CommitField: View {
    let title: String
    let value: String
    var prompt: String = ""
    var autocapitalize = true
    let onCommit: (String) -> Void

    @State private var text = ""
    @FocusState private var focused: Bool

    var body: some View {
        LabeledContent(title) {
            TextField(title, text: $text, prompt: Text(prompt))
                .multilineTextAlignment(.trailing)
                .textInputAutocapitalization(autocapitalize ? .words : .never)
                .autocorrectionDisabled()
                .focused($focused)
                .submitLabel(.done)
                .onSubmit(commit)
        }
        .onAppear { text = value }
        .onChange(of: value) { _, new in if !focused { text = new } }
        .onChange(of: focused) { _, isFocused in if !isFocused { commit() } }
    }

    private func commit() {
        let trimmed = text.trimmingCharacters(in: .whitespacesAndNewlines)
        if trimmed != value { onCommit(trimmed) }
    }
}

/// −/+ stepper matching the desk's 10-point steps.
struct LevelRow: View {
    let title: String
    let value: Int
    let range: ClosedRange<Int>
    var step = 10
    let onChange: (Int) -> Void

    var body: some View {
        Stepper(value: Binding(get: { value }, set: { onChange($0) }), in: range, step: step) {
            LabeledContent(title, value: "\(value)%")
        }
    }
}

/// "HH:MM" <-> Date for DatePicker (wall clock; zone handled by the server).
enum ClockText {
    static func date(_ hhmm: String) -> Date {
        let parts = hhmm.split(separator: ":").compactMap { Int($0) }
        var c = DateComponents()
        c.hour = parts.first ?? 0
        c.minute = parts.count > 1 ? parts[1] : 0
        return Calendar.current.date(from: c) ?? .now
    }

    static func text(_ date: Date) -> String {
        let c = Calendar.current.dateComponents([.hour, .minute], from: date)
        return String(format: "%02d:%02d", c.hour ?? 0, c.minute ?? 0)
    }
}
