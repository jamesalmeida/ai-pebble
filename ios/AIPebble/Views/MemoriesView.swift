import SwiftUI

/// `memories:*` — what the friend remembers (#7 / #56). ~2000 characters total.
struct MemoriesView: View {
    let pebble: Pebble
    @Environment(AppSession.self) private var session
    @State private var list: MemoryList?
    @State private var draft = ""
    @State private var hint: String?
    @State private var confirmClear = false

    var body: some View {
        List {
            Section {
                TextField("Add a fact, e.g. “Loves dinosaurs”", text: $draft, axis: .vertical)
                    .onSubmit(add)
                Button("Add", action: add)
                    .disabled(draft.trimmingCharacters(in: .whitespaces).isEmpty)
            } footer: {
                if let hint { Text(hint) }
            }
            Section {
                if let list {
                    if list.memories.isEmpty {
                        Text("Nothing remembered yet.").foregroundStyle(.secondary)
                    }
                    ForEach(list.memories) { memory in
                        VStack(alignment: .leading, spacing: 2) {
                            Text(memory.text)
                            Text(memory.source == "parent" ? "Added by you" : "Learned in conversation")
                                .font(.caption)
                                .foregroundStyle(.secondary)
                        }
                    }
                    .onDelete { offsets in
                        for i in offsets { remove(list.memories[i]) }
                    }
                } else {
                    ProgressView()
                }
            } header: {
                Text("Remembered")
            } footer: {
                if let list { Text("\(Int(list.usedChars)) of 2000 characters used.") }
            }
            if let list, !list.memories.isEmpty {
                Section {
                    Button("Clear all memories", role: .destructive) { confirmClear = true }
                }
            }
        }
        .navigationTitle("Memories")
        .confirmationDialog("Clear every memory for \(pebble.name)?", isPresented: $confirmClear, titleVisibility: .visible) {
            Button("Clear all", role: .destructive) {
                Task { try? await session.client.mutation("memories:clear", with: ["deviceId": pebble.id]) }
            }
        }
        .task(id: pebble.id) {
            for await value in session.feed("memories:listForDevice", ["deviceId": pebble.id], as: MemoryList.self) {
                list = value
            }
        }
    }

    private func add() {
        let text = draft.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !text.isEmpty else { return }
        Task {
            do {
                let result: MemoryAddResult = try await session.client.mutation(
                    "memories:add", with: ["deviceId": pebble.id, "text": text]
                )
                if result.ok {
                    draft = ""
                    hint = result.already ? "Already saved." : "Saved."
                } else {
                    hint = Self.message(for: result.reason)
                }
            } catch {
                hint = "Couldn't save. Check your connection."
            }
        }
    }

    private func remove(_ memory: MemoryList.Memory) {
        Task {
            try? await session.client.mutation(
                "memories:remove", with: ["deviceId": pebble.id, "memoryId": memory.id]
            )
        }
    }

    /// Same wording as the web desk (`addMemoryHint`).
    private static func message(for reason: String?) -> String {
        switch reason {
        case "budget": "Memory is full — delete a fact to make room."
        case "blocked": "That fact isn’t allowed."
        case "child_name", "assistant_name": "Use the name fields in Settings."
        case "too_long", "too_short", "empty": "Couldn’t add that — try a shorter everyday fact."
        default: "Couldn’t add that — try again."
        }
    }
}
