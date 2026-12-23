import Foundation

/// One thing the window asks of the code it runs (`python -m tools.builder_jobs …`) and how it reads the answer; made
/// only by `Ask` below. The code is updated without the window (launcher/code_updates.py; user 2026-12-22: "以后更新 我们
/// 只更新代码"), so a window that is out goes on asking newer code. launcher/tests/test_launcher_questions.py builds this
/// file with Reports.swift and gives it the code's own answers, and a code update is tried the same way with these files of
/// every Launcher it is for. So nothing here needs AppKit or another file of the window.
struct Question<Answer: Decodable> {
    let arguments: [String]
    private let page: Bool   // answered as a page's: {"ok": true, "result": …} or {"ok": false, "error": "<words>"}

    fileprivate init(_ arguments: [String]) { self.arguments = arguments; page = false }

    fileprivate init(_ tab: String, _ action: String, _ app: String, _ args: [String: Any] = [:]) {
        // strings, numbers, booleans, null and lists of them (Ask's own): they always encode
        let json = String(decoding: try! JSONSerialization.data(withJSONObject: args), as: UTF8.self)
        arguments = ["tab", tab, action, "--app", app, "--args", json]
        page = true
    }

    /// The answer in what the job printed; a page's refusal throws its words.
    func read(_ printed: Data) throws -> Answer {
        guard page else { return try JSONDecoder().decode(Answer.self, from: printed) }
        guard let object = try JSONSerialization.jsonObject(with: printed) as? [String: Any] else {
            throw Refused(message: String(decoding: printed, as: UTF8.self))
        }
        guard object["ok"] as? Bool == true, let result = object["result"] else {
            throw Refused(message: object["error"] as? String ?? String(decoding: printed, as: UTF8.self))
        }
        return try JSONDecoder().decode(Answer.self, from: JSONSerialization.data(withJSONObject: result, options: .fragmentsAllowed))
    }
}

struct Refused: LocalizedError { let message: String; var errorDescription: String? { message } }

/// Everything the window asks. The jobs are tools/builder_jobs/__main__.py's; the pages besides building (the old
/// window's Settings, Mods, Controls, Storage and Saves, moved here 2026-11-12) are the ACTIONS of tab_<page>.py, which
/// hold the rules: the window shows what they say.
enum Ask {
    static func apps(in folder: String) -> Question<InstalledReport> {
        Question(["apps"] + (folder.isEmpty ? [] : ["--apps-dir", folder]))
    }
    static func files(_ paths: [String], keys: String?, openFonts: Bool) -> Question<ClassifyReport> {
        Question(["classify"] + paths + (keys.map { [$0] } ?? []) + (openFonts ? ["--open-fonts"] : []))
    }
    static func checks(work: String) -> Question<ChecksReport> { Question(["checks", "--work", work]) }
    /// A build or an update, answered with a line for each event; request: a BuildRequest's file.
    static func build(_ request: String) -> Question<BuildEvent> { Question(["build", request]) }
    /// The waiting error reports are sent; nothing of the answer is read.
    static func reports() -> Question<Unread> { Question(["reports"]) }

    static func settings(_ app: String) -> Question<SettingsState> { Question("settings", "state", app) }
    static func choose(_ app: String, option: String, choice: String) -> Question<SettingsState> {
        Question("settings", "choose", app, ["option": option, "choice": choice])
    }
    static func gpu(_ app: String) -> Question<GPUProbe> { Question("settings", "probe", app) }
    static func play(_ app: String, gpu: String) -> Question<Played> { Question("settings", "play", app, ["gpu": gpu]) }

    /// The full read (imports, checks again), on opening the page; a change is answered with a quick one.
    static func mods(_ app: String) -> Question<ModsState> { Question("mods", "state", app, ["full": true]) }
    static func addMod(_ app: String, path: String) -> Question<ModsState> { Question("mods", "add", app, ["path": path]) }
    static func enableMod(_ app: String, _ mod: String, _ on: Bool) -> Question<ModsState> {
        Question("mods", "enable", app, ["mod": mod, "on": on])
    }
    static func includeModCode(_ app: String, _ mod: String, _ on: Bool) -> Question<ModsState> {
        Question("mods", "code", app, ["mod": mod, "on": on])
    }
    static func moveMod(_ app: String, _ mod: String, by step: Int) -> Question<ModsState> {
        Question("mods", "move", app, ["mod": mod, "step": step])
    }
    static func removeMod(_ app: String, _ mod: String) -> Question<ModsState> { Question("mods", "remove", app, ["mod": mod]) }
    static func removeModBackups(_ app: String, _ names: [String]) -> Question<ModsState> {
        Question("mods", "remove_backups", app, ["names": names])
    }
    static func applyMods(_ app: String) -> Question<ModsApplied> { Question("mods", "apply", app) }

    static func controls(_ app: String) -> Question<ControlsView> { Question("controls", "state", app) }
    static func setController(_ app: String, _ id: String) -> Question<ControlsView> {
        Question("controls", "answer", app, ["controller": id])
    }
    /// The page keeps only the last answer: its token and the pending layout go back with every call.
    private static func pending(_ v: ControlsView, _ more: [String: Any] = [:]) -> [String: Any] {
        more.merging(["token": v.token, "desired": v.desired.mapValues { $0.map { $0 as Any } ?? NSNull() },
                      "converted": v.converted]) { mine, _ in mine }
    }
    /// confirmed: the page asked `confirm` of the answer to the same question, and the player agreed.
    static func swapButton(_ app: String, _ v: ControlsView, input: String, button: String, confirmed: Bool) -> Question<ControlsView> {
        Question("controls", "swap", app, pending(v, ["input": input, "button": button, "confirmed": confirmed]))
    }
    static func xboxLetters(_ app: String, _ v: ControlsView, confirmed: Bool) -> Question<ControlsView> {
        Question("controls", "xbox_letters", app, pending(v, ["confirmed": confirmed]))
    }
    static func saveControls(_ app: String, _ v: ControlsView) -> Question<ControlsView> { Question("controls", "save", app, pending(v)) }
    static func restoreControls(_ app: String, _ v: ControlsView) -> Question<ControlsView> {
        Question("controls", "restore", app, ["token": v.token])
    }
    static func buttonIcons(_ app: String) -> Question<ControlsIcons> { Question("controls", "icons_info", app) }
    static func makeButtonIcons(_ app: String, installEnv: Bool, switchOff: [String]) -> Question<IconsMade> {
        Question("controls", "icons", app, ["install_env": installEnv, "switch_off": switchOff])
    }
    static func keyboard(_ app: String) -> Question<KeyboardLayout> { Question("controls", "keyboard", app) }

    static func storage(_ app: String) -> Question<StorageState> { Question("storage", "state", app) }
    static func measure(_ app: String, folder: String) -> Question<StorageState.Folder> {
        Question("storage", "measure", app, ["folder": folder])
    }
    static func safeClean(_ app: String) -> Question<StorageCleaned> { Question("storage", "safe_clean", app) }
    static func uninstallPlan(_ app: String, saves: Bool) -> Question<UninstallPlan> {
        Question("storage", "uninstall_plan", app, ["saves": saves])
    }
    /// Asked only once the player agreed to uninstallPlan's question.
    static func uninstall(_ app: String, saves: Bool) -> Question<Uninstalled> {
        Question("storage", "uninstall", app, ["saves": saves, "confirmed": true])
    }
    static func memorySaver(_ app: String) -> Question<GameSwitch> { Question("storage", "memory_saver", app) }
    static func setMemorySaver(_ app: String, _ on: Bool) -> Question<GameSwitch> {
        Question("storage", "set_memory_saver", app, ["on": on])
    }
    static func diagnostics(_ app: String) -> Question<GameSwitch> { Question("storage", "diagnostics", app) }
    static func setDiagnostics(_ app: String, _ on: Bool) -> Question<GameSwitch> {
        Question("storage", "set_diagnostics", app, ["on": on])
    }

    static func saves(_ app: String) -> Question<SavesState> { Question("saves", "state", app) }
    /// root: another folder than the game's own for backups.
    static func backUp(_ app: String, _ source: SavesState.Source, label: String, root: String?) -> Question<SavesDone> {
        var args = ["kind": source.kind, "title_id": source.title_id, "label": label]
        if let root { args["root"] = root }
        return Question("saves", "backup", app, args)
    }
    static func restorePlan(_ app: String, backup: String) -> Question<RestorePlan> {
        Question("saves", "plan", app, ["backup": backup])
    }
    static func restore(_ app: String, _ plan: RestorePlan) -> Question<SavesDone> {
        Question("saves", "restore", app, ["backup": plan.backup.path, "plan_id": plan.plan_id])
    }
    /// path: one backup; nil: the folder they are in.
    static func reveal(_ app: String, path: String?) -> Question<SavesRevealed> {
        Question("saves", "reveal", app, path.map { ["path": $0] } ?? [:])
    }
}

/// An answer that brings texts by name. `Word` lists every name the window uses, so the test knows when one is gone.
protocol Worded {
    associatedtype Word: CaseIterable, RawRepresentable where Word.RawValue == String
    var words: [String: String] { get }
}
extension Worded {
    func word(_ word: Word) -> String { words[word.rawValue] ?? word.rawValue }
}

struct Unread: Decodable {}

/// The Mac's one job as another program started it (Builder/jobs/current.json, tools/builder_jobs/shared.py); events is
/// its file of BuildEvent lines, last.ndjson beside it once the job ended.
struct RunningJob: Decodable { let pid: Int; let source, app, events: String? }

// --- Settings (tab_settings.py) ---

struct SettingsState: Decodable {
    struct Choice: Decodable, Hashable { let id: String; let label: String }
    struct Option: Decodable, Identifiable { let id, label, description, `where`: String; let choices: [Choice]; let chosen: String }
    let name: String
    let version: String
    let reason: String
    let options: [Option]
    let notes: [String]
}

/// Whether this Mac's GPU makes frames in between (MetalFX): a word T.gpu knows, else shown as unknown.
struct GPUProbe: Decodable { let gpu: String }

struct Played: Decodable { let ok: Bool; let reason: String; let detail: String; let held: [String] }

// --- Mods (tab_mods.py) ---

struct ModsState: Decodable, Worded {
    struct Mod: Decodable, Identifiable {
        let id, name: String
        let enabled, valid, bad: Bool
        let code: Bool?                 // nil: no code a build can merge, so no code switch
        let details: [String]
        let confirm_remove: String
    }
    struct Backups: Decodable { let names: [String]; let text, confirm: String }
    struct Status: Decodable { let ok: Bool; let text: String }
    let name, version, reason, note, empty: String
    let checked: Bool
    let changed, code_pending, not_applied, switched_off, code_line: String
    let mods: [Mod]
    let backups: Backups?
    let labels: [String: String]
    let archives: [String]
    let status: Status?             // only in the answer of addMod
    struct Offer: Decodable { let title, text, button, install: String }
    let offer: Offer?               // a mod installed with one click (tab_mods._offer), while it is not on the page

    enum Word: String, CaseIterable { case add, add_archive, adding, remove, remove_backups, code_toggle, apply, applying }
    var words: [String: String] { labels }
}

struct ModsApplied: Decodable { let ok: Bool; let message: String; let lines: [String]; let state: ModsState }

// --- Controls (tab_controls.py) ---

struct ControlsView: Decodable, Worded {
    struct Answer: Decodable, Hashable { let id, label: String }
    struct Row: Decodable, Identifiable {
        let input, name, shown, custom, caption: String
        let button: String?
        let changed: Bool
        var id: String { input }
    }
    struct Pad: Decodable, Identifiable { let id, label, custom, caption: String; let input: String? }
    let game, title, token, mode, broken, message, confirm: String
    let which, ask, pending, on_disk, ok: Bool
    let answers: [Answer]
    let answer: String?
    let rows: [Row]
    let buttons: [Pad]
    let desired: [String: String?]
    let converted, convert: [String]
    let texts: [String: String]

    enum Word: String, CaseIterable { case note, which, preset, preset_note, pick, restore, cancel, save, saving, confirm_restore }
    var words: [String: String] { texts }
    var editable: Bool { !rows.isEmpty }
}

struct ControlsIcons: Decodable {
    let offered, outdated: Bool
    let reason, line, button, env, download, switch_off, kept, making: String
    let font_mods: [String]
}

struct IconsMade: Decodable { let ok: Bool; let message: String; let icons: ControlsIcons }

struct KeyboardLayout: Decodable, Worded {
    struct Action: Decodable, Identifiable { let id, title: String; let keys: [String] }
    struct Key: Decodable { let name, label: String; let actions: [String] }
    let source, note, `where`: String
    let texts, formats: [String: String]
    let actions: [Action]
    let keys: [String: Key]

    enum Word: String, CaseIterable {
        case title, note, start, stop, stopped, running, none      // texts
        case key, modifiers, char, code, actions, unbound          // formats
    }
    var words: [String: String] { texts.merging(formats) { text, _ in text } }
    func format(_ word: Word, _ values: [String: String]) -> String {
        values.reduce(self.word(word)) { $0.replacingOccurrences(of: "{\($1.key)}", with: $1.value) }
    }
}

// --- Storage (tab_storage.py) ---

struct StorageState: Decodable {
    struct Size: Decodable { let bytes: Int; let files: Int; let shown: String; let errors: [String] }
    struct Folder: Decodable, Identifiable {
        let id, label, path, kind, `where`, note: String
        let exists, movable: Bool
        let prunable: Bool?   // the game has work_prune.py: the work folder's 安全清理空间 button
        let size: Size?
        let detail, confirm: String
    }
    let title: String
    let note: String
    let folders: [Folder]
    static let workFolder = "work"   // the id of the one that is cleaned
}

struct StorageCleaned: Decodable { let message: String }

struct UninstallPlan: Decodable {
    struct Item: Decodable, Identifiable { let id, label, path, size, stays: String }
    let items: [Item]
    let saves: Bool
    let busy, confirm: String
}

struct Uninstalled: Decodable { let message: String; let app_gone: Bool }

/// A card switch's state (memory_saver.py state): the game reads its file at its next start.
struct GameSwitch: Decodable { let available: Bool; let on: Bool; let file: String; let unknown_word: String? }

// --- Saves (tab_saves.py) ---

struct SavesState: Decodable {
    struct Source: Decodable, Identifiable {
        let kind, title_id, game, path, name, line: String
        let files, bytes: Int
        let can_backup: Bool
        var id: String { "\(kind)/\(title_id)" }
    }
    struct Backup: Decodable, Identifiable {
        let path, name, game, game_name, title_id, source, created, size, line: String
        let files, bytes, hashed: Int
        var id: String { path }
    }
    let game_name, note, hash_note, root, root_line, backups_line, running_line: String
    let sources: [Source]
    let backups: [Backup]
    let running: Bool
}

struct RestorePlan: Decodable, Identifiable {
    struct Counts: Decodable { let write, kept, same: Int }
    let backup: SavesState.Backup
    let target: String
    let write, kept, same: [String]
    let counts: Counts
    let plan_id, message, kept_line: String
    let running: Bool
    var id: String { plan_id }
}

struct SavesDone: Decodable { let message: String }
struct SavesRevealed: Decodable { let opened: String }
