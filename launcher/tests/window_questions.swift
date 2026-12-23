import Foundation

/// The window without its views: it asks everything Ask has (Questions.swift) as the pages do and reads each answer as they
/// do. _window.py starts it, runs the jobs it asks for with the code under test and makes what `given` names;
/// test_launcher_questions.py judges what it says. A code update is tried with this file, Reports.swift and Questions.swift of
/// every Launcher it is for, against newer code: what is given here, and how the two talk, may grow but not change.
///   argv[1]  {"<name>": "<path>"}        argv[2...]  the parts to ask, every one without any
///   out  {"ask": [arguments of a job]}   in  {"printed": "<what the job printed>"}
///   out  {"problem": "<words>"}          what a player would see go wrong
///   out  {"never": ["Type.field"]}       at the end: what no answer filled, so nothing shows it is still read right
@main enum Window {
    static let parts = [("build", build), ("settings", settings), ("mods", mods), ("controls", controls), ("storage", storage),
                        ("saves", saves)]

    /// What stays empty in these answers, and why that is right.
    static let empty = [
        "ClassifyReport.Plan.font_block": "missing fonts are replaced without a word since 2026-11-20 (classify.py)",
        "StorageState.Size.errors": "only a file that cannot be read has one",
        "BuildEvent.state": "of a `code` line, which the Launcher's own bundled_job.py prints (test_launcher_code_window.py)",
        "BuildEvent.done": "as state", "BuildEvent.number": "as state", "BuildEvent.new": "as state",
    ]

    static func main() {
        let chosen = CommandLine.arguments.dropFirst(2)
        for (name, part) in parts where chosen.isEmpty || chosen.contains(name) { part() }
        say(["never": filled.filter { !$0.value && empty[$0.key] == nil }.keys.sorted()])
    }

    // --- the build page and the cards ---

    static func build() {
        let files = given("files"), app = given("app"), oot = given("oot")
        ask(Ask.apps(in: ""))
        ask(Ask.apps(in: given("apps")))
        ask(Ask.checks(work: given("folder")))
        ask(Ask.reports())
        ask(Ask.files([files], keys: nil, openFonts: false))                                    // dropped before the keys
        ask(Ask.files([given("compiled")], keys: given("keys"), openFonts: true))              // a game this Mac has no tools for
        guard let plan = ask(Ask.files([files], keys: given("keys"), openFonts: false))?.plan else { return }
        // the requests of Model.swift: build, quickStart, updateShaders, update (install: the Mods page's, below)
        follow(BuildRequest(plan: plan, output_dir: given("new"), work_root: given("work"), platform: "macos", app: nil, quick: nil))
        follow(BuildRequest(plan: plan, output_dir: given("new"), work_root: given("work"), platform: "macos", app: app, quick: nil))
        follow(BuildRequest(plan: plan, output_dir: given("fails"), work_root: given("work"), platform: "macos", app: nil, quick: nil), ok: false)
        follow(BuildRequest(update: oot, quick: true))
        follow(BuildRequest(update: oot, shaders: true))
        follow(BuildRequest(update: app, work: nil))
        follow(BuildRequest(update: app, work: given("moved")))
        let shown: Set = ["plan", "stage", "step", "progress", "log", "done"]
        if !shown.isSubset(of: events) { problem("build: it never said \(shown.subtracting(events).sorted())") }
    }

    static var events: Set<String> = []

    /// A build or an update: each line is an event, the last says how it ended; and the job as another window finds it.
    static func follow(_ request: BuildRequest, ok: Bool = true) {
        let file = URL(fileURLWithPath: given("folder")).appendingPathComponent("request.json")
        try! JSONEncoder().encode(request).write(to: file)
        let question = Ask.build(file.path)
        var last: BuildEvent?
        for line in job(question.arguments).split(separator: 0x0A) {
            do {
                let event = try question.read(Data(line))
                look(event); events.insert(event.event); last = event
            } catch { problem("build: \(error) in \(String(decoding: line.prefix(300), as: UTF8.self))") }
        }
        if last?.event != "done" || last?.ok != ok { problem("build: it ended with \(last?.event ?? "nothing"): \(last?.message ?? "no words")") }
        do {
            look(try JSONDecoder().decode(RunningJob.self, from: Data(contentsOf: URL(fileURLWithPath: given("running")))))
        } catch { problem("build: the running job's record: \(error)") }
    }

    // --- the pages ---

    static func settings() {
        let app = given("app")
        guard let state = ask(Ask.settings(app)) else { return }
        for option in state.options {
            if let choice = option.choices.last { ask(Ask.choose(app, option: option.id, choice: choice.id)) }
        }
        refused(Ask.choose(app, option: "none", choice: "none"))
        if ask(Ask.gpu(app))?.gpu != "yes" { problem("settings: the GPU's answer is not one the window knows") }
        ask(Ask.play(app, gpu: "no"))   // so the interpolation chosen above is held back
    }

    static func mods() {
        let app = given("app"), oot = given("oot")
        ask(Ask.mods(app))
        guard let mod = ask(Ask.addMod(app, path: given("mod")))?.mods.first else { return problem("mods: none was added") }
        ask(Ask.enableMod(app, mod.id, true))
        if let other = ask(Ask.addMod(app, path: given("code_mod")))?.mods.last {
            ask(Ask.includeModCode(app, other.id, true))
            ask(Ask.moveMod(app, other.id, by: -1))
            ask(Ask.moveMod(app, other.id, by: 1))
            ask(Ask.removeMod(app, other.id))
        }
        refused(Ask.addMod(app, path: given("folder") + "/none"))
        if let own = ask(Ask.mods(app))?.backups { ask(Ask.removeModBackups(app, own.names)) }
        ask(Ask.applyMods(app))
        if let broken = ask(Ask.addMod(app, path: given("broken_mod")))?.mods.last {   // the page says what went wrong
            ask(Ask.enableMod(app, broken.id, true))
            if ask(Ask.applyMods(app))?.ok != false { problem("mods: a broken one was applied") }
            ask(Ask.removeMod(app, broken.id))
        }
        if let offer = ask(Ask.mods(oot))?.offer { follow(BuildRequest(app: oot, install: offer.install)) }
    }

    static func controls() {
        let app = given("app")
        ask(Ask.controls(app))   // it asks which controller this is
        guard let first = ask(Ask.setController(app, "xbox")) else { return }
        guard let custom = first.buttons.first(where: { !$0.custom.isEmpty }),
              let row = first.rows.first(where: { $0.button != nil && $0.button != custom.id }) else {
            return problem("controls: no button with a line of the player's own, or no other row")
        }
        let asked = ask(Ask.swapButton(app, first, input: row.input, button: custom.id, confirmed: false))
        if asked?.confirm.isEmpty != false { problem("controls: the player's own line would be converted unasked") }
        guard let pending = ask(Ask.swapButton(app, first, input: row.input, button: custom.id, confirmed: true)),
              let letters = ask(Ask.xboxLetters(app, pending, confirmed: false)),
              let saved = ask(Ask.saveControls(app, letters)) else { return }
        if !letters.pending || !saved.ok || saved.pending { problem("controls: not saved: \(saved.message)") }
        ask(Ask.restoreControls(app, saved))
        ask(Ask.keyboard(app))
        if let icons = ask(Ask.buttonIcons(app)) { ask(Ask.makeButtonIcons(app, installEnv: true, switchOff: icons.font_mods)) }
    }

    static func storage() {
        let oot = given("oot"), old = given("old")
        ask(Ask.measure(oot, folder: StorageState.workFolder))
        let work = ask(Ask.storage(oot))?.folders.first { $0.id == StorageState.workFolder }
        if work?.prunable != true { problem("storage: no safe clean for Ocarina of Time's work folder") }
        ask(Ask.safeClean(oot))
        refused(Ask.measure(oot, folder: "none"))
        ask(Ask.memorySaver(oot))
        for on in [true, false] {
            if ask(Ask.setMemorySaver(oot, on))?.on != on { problem("storage: the memory saver is not \(on)") }
            if ask(Ask.setDiagnostics(oot, on))?.on != on { problem("storage: the diagnostics are not \(on)") }
        }
        ask(Ask.diagnostics(oot))
        ask(Ask.uninstallPlan(old, saves: true))
        if ask(Ask.uninstall(old, saves: true))?.app_gone != true { problem("storage: the game is still there") }
    }

    static func saves() {
        let app = given("app")
        guard let save = ask(Ask.saves(app))?.sources.first(where: { $0.can_backup }) else { return problem("saves: nothing to back up") }
        ask(Ask.backUp(app, save, label: "", root: nil))
        ask(Ask.backUp(app, save, label: "before-the-end", root: given("elsewhere")))
        guard let backup = ask(Ask.saves(app))?.backups.first else { return problem("saves: the backup is not listed") }
        // the player played on: one file written, one kept, one the same
        let folder = URL(fileURLWithPath: save.path)
        for name in ["save/0/progress.sav", "save/0/new.sav"] { try! Data("later".utf8).write(to: folder.appendingPathComponent(name)) }
        guard let plan = ask(Ask.restorePlan(app, backup: backup.path)) else { return }
        ask(Ask.restore(app, plan))
        refused(Ask.restore(app, plan))   // the save is not what the plan was made of
        ask(Ask.reveal(app, path: nil))
        ask(Ask.reveal(app, path: backup.path))
    }

    // --- asking and reading ---

    static func given(_ name: String) -> String {
        struct Paths { static let all = try! JSONDecoder().decode([String: String].self, from: Data(CommandLine.arguments[1].utf8)) }
        guard let path = Paths.all[name] else { fatalError("nothing was given for \(name)") }
        return path
    }

    static func say(_ what: [String: Any]) {
        FileHandle.standardOutput.write(try! JSONSerialization.data(withJSONObject: what) + Data("\n".utf8))
    }

    static func problem(_ words: String) { say(["problem": words]) }

    /// What a job printed.
    static func job(_ arguments: [String]) -> Data {
        say(["ask": arguments])
        let answer = readLine().flatMap { try? JSONDecoder().decode([String: String].self, from: Data($0.utf8)) }
        return Data((answer?["printed"] ?? "").utf8)
    }

    @discardableResult static func ask<A>(_ question: Question<A>) -> A? {
        do {
            let answer = try question.read(job(question.arguments))
            look(answer)
            if let texts = answer as? any Worded { missing(texts) }
            return answer
        } catch {
            problem("\(question.arguments.prefix(3).joined(separator: " ")): \((error as? Refused)?.message ?? "\(error)")")
            return nil
        }
    }

    /// What the code refuses is said in its words, which the page shows.
    static func refused<A>(_ question: Question<A>) {
        let name = question.arguments.prefix(3).joined(separator: " ")
        do {
            _ = try question.read(job(question.arguments))
            problem("\(name): not refused")
        } catch let refusal as Refused where !refusal.message.isEmpty && !refusal.message.contains("\"ok\"") {
        } catch { problem("\(name): refused without words: \(error)") }
    }

    /// The names of the texts this window shows, all there.
    static func missing<W: Worded>(_ texts: W) {
        for word in W.Word.allCases where (texts.words[word.rawValue] ?? "").isEmpty { problem("\(W.self) has no text \"\(word.rawValue)\"") }
    }

    /// Each optional value, list and dictionary of the answers ("Type.field"): whether one ever held something.
    static var filled: [String: Bool] = [:]

    static func look(_ value: Any, _ field: String? = nil) {
        let mirror = Mirror(reflecting: value)
        func holds(_ something: Bool) { if let field { filled[field] = filled[field] == true || something } }
        switch mirror.displayStyle {
        case .optional:
            guard let inside = mirror.children.first?.value else { return holds(false) }
            let several = [.collection, .dictionary].contains(Mirror(reflecting: inside).displayStyle)
            if !several { holds(true) }
            look(inside, several ? field : nil)
        case .collection, .dictionary:
            holds(!mirror.children.isEmpty)
            for child in mirror.children { look(child.value) }
        case .tuple:
            for child in mirror.children { look(child.value) }
        case .struct:
            let type = String(reflecting: mirror.subjectType).split(separator: ".").dropFirst().joined(separator: ".")
            for child in mirror.children { look(child.value, child.label.map { "\(type).\($0)" }) }
        default: break
        }
    }
}
