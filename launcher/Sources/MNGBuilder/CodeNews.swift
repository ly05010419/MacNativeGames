import Foundation

/// What the window reads about new code (launcher/code_updates.py): the `code` events of a job, what `news` prints and
/// sources/code-check.json. Only reading, and no other file needed: launcher/tests/test_launcher_code_window.py builds
/// this with Reports.swift and gives it what the real program writes.
enum CodeNews {
    /// A code update as a file, for a network that does not reach the addresses: MNG-Code-<number>.mngcode.
    static func isPackage(_ url: URL) -> Bool { url.pathExtension.lowercased() == "mngcode" }

    /// How far a job is with getting the newest code, from its `code` events; nil once it has it and goes on with its work.
    struct Step: Equatable {
        let state: String   // looking, waiting, downloading, installing
        let done: Int, total: Int   // bytes, while downloading

        init?(state: String?, done: Int?, total: Int?) {
            guard let state, state != "ready" else { return nil }
            self.state = state; self.done = done ?? 0; self.total = total ?? 0
        }

        var part: Double? { state == "downloading" && total > 0 ? min(1, Double(done) / Double(total)) : nil }
    }

    /// What `news` prints: the number of the newest code known and of the one that is here.
    struct Numbers: Decodable, Equatable {
        var code: Int?, here: Int?
        var newer: Bool { (code ?? 0) > (here ?? 0) }
    }

    struct Item: Decodable, Equatable { let zh: String, en: String }

    /// One code update and what it brings.
    struct Update: Equatable { let number: Int; let day: Date?; let items: [Item] }

    /// code-check.json: the newest code's number and every update since the code this Launcher carries, the newest first.
    /// nil when it is about another Launcher's code (`carried` names ours: MNGSourceArchiveSHA256) or not there yet.
    static func read(_ file: Data?, carried: String) -> (code: Int?, updates: [Update])? {
        struct State: Decodable {
            struct Notes: Decodable { let number: Int; let time: String?; let items: [Item] }
            struct Code: Decodable { let number: Int; let notes: [Notes]? }
            let `for`: String
            let carried: Int?
            let code: Code?
        }
        guard let file, let state = try? JSONDecoder().decode(State.self, from: file), state.for == carried else { return nil }
        let days = ISO8601DateFormatter()
        let updates = (state.code?.notes ?? []).filter { $0.number > (state.carried ?? 0) }.sorted { $0.number > $1.number }
            .map { Update(number: $0.number, day: $0.time.flatMap(days.date), items: $0.items) }
        return (state.code?.number, updates)
    }
}
