import AppKit
import Foundation

/// The window's state: the dropped files and what the job layer made of them, this Mac's checks, and one build at a
/// time. Paths are remembered (UserDefaults), never the files' contents.
@MainActor
final class Model: ObservableObject {
    enum Phase: Equatable { case idle, building, cancelling, done, failed, cancelled }

    @Published var paths: [String] = []
    @Published var keysPath: String?
    @Published var report: ClassifyReport?
    @Published var classifyError: String?
    /// 用开源字体 (user 2026-11-18): a game file without system fonts builds with the open-source Noto fonts; chosen
    /// files of another game, or Choose Again, ask again.
    @Published var openFonts = false
    @Published var checks: [ChecksReport.Check] = []
    @Published var phase: Phase = .idle
    @Published var stage = ""
    @Published var stageText = ""
    @Published var stageNumber: (Int, Int)?   // build_app.py's 'i/4' stage: (i, 4)
    @Published var step = ""
    @Published var stepIndex = 0              // the running step's number (its log is the n-th the build started)
    @Published var stepsLast: Int?            // the steps the same kind of build took on this Mac last time
    @Published var stepCount: (Int, Int)?
    @Published var stepLeft: Double?      // the running step's seconds left (its counter's rate, else last time)
    @Published var fraction = 0.0
    @Published var left: Double?
    @Published var elapsed = 0.0
    @Published var measured = false
    @Published var lines: [String] = []
    @Published var failure: BuildEvent?
    @Published var appPath: String?
    @Published var note = ""            // the Mods page's line after a build (a code patch, mods to apply again)
    @Published var installed: [InstalledReport.App] = []
    @Published var installedLoaded = false   // the first scan finished: until then no game is shown as missing
    @Published var installedError: String?   // why the last scan failed (the home page shows it)
    /// A newer MNG Launcher release: the update button, and the 新功能 sheet with its update notes (WhatsNew.swift)
    @Published var newerLauncher: (version: String, url: URL, notes: [WhatsNew.Item])?
    // The Launcher replacing itself with that release (LauncherUpdate.swift: the button at the home page's top right)
    @Published var launcherUpdate: LauncherUpdate.Phase = .idle
    @Published var launcherUpdateManual: URL?   // where a person downloads it instead, offered when the update failed
    var launcherUpdateJob: Job?
    // New code without a new Launcher (CodeUpdate.swift)
    @Published var codeStep: CodeNews.Step?                   // the running job is still getting it; nil: at work
    @Published var codeUpdate = CodeUpdate.Phase.idle         // got outside a build: a dropped file, the Build page
    @Published var codeUpdates: [CodeNews.Update] = []        // each one's notes, for the 这次更新 sheet
    @Published var codeNumbers = CodeNews.Numbers()           // the newest known and the one here
    var codeJob: Job?
    var codeNext: URL?                                        // a file dropped while codeJob runs
    private var codeSeconds = 0.0                             // what getting it took, before the build's own clock starts
    @Published var updating: String?     // the installed app being updated (its progress shows in its list)
    /// A job is running now. `updating` names the app the last job was for and stays after it ends (its card keeps the
    /// result and the log), so it never means "busy": a reporter (2026-11-17) found Start grey after a `mng.py build`
    /// until the Launcher was reopened, and the Storage page's buttons stayed off the same way.
    var jobRunning: Bool { phase == .building || phase == .cancelling }
    /// No job starts now: one is running, or the Launcher is being replaced, whose Python it would run with.
    var busy: Bool { jobRunning || launcherUpdateRunning }
    @Published var kind = "full"         // express, fast or full: what the running job does
    @Published var page = "home"         // the page shown: home (the games) or build
    /// The game a build from the Build page just made: the home page opens with its case in the middle (user 2026-11-18:
    /// "安装 完了 不返回首页").
    @Published var homeGame: String?
    // Consumed once when leaving the add-game wizard. A completed build takes precedence.
    var returnCase: (game: String, filter: ShelfFilter, query: String, firstTile: Int)?
    private var jobGameId: String?       // the running job's game (its 'plan' event)
    @Published var buildFor: String?     // the game a card's plus chose for the Build page (its files go to step 1)
    @Published var quickStart = false    // 快速启动: build with only the title's shaders (Model.quickGames)
    /// The log of the job that failed last, which the terminal page's AI is asked about.
    var failureLog: String? { failure.flatMap { $0.step_log ?? $0.log } }
    /// Step 3's place, chosen by the player, no default (user 2026-11-17: "让用户 自己选择位置 不要有默认位置，用户选一个
    /// 位置 自动生成app目录和build目录 然后打包"): a new app goes into <location>/app, its build's work files into
    /// <location>/build/<game>; both are made when the build starts. Empty until chosen, and a new app is not built then.
    /// An installed app is updated where it is, with the work folder it records (build_app.default_work), as before.
    @Published var location: String { didSet { save(); Task { await runChecks() } } }
    var outputDir: String { location.isEmpty ? "" : (location as NSString).appendingPathComponent("app") }
    var workRoot: String { location.isEmpty ? "" : (location as NSString).appendingPathComponent("build") }
    /// The installed app of the current plan's game, which a build updates in place.
    var installedAppForPlan: String? { plan?.game.flatMap { g in installed.first(where: { $0.game == g })?.app } }
    /// A new app would be made and no location is chosen yet.
    var needsLocation: Bool { location.isEmpty && installedAppForPlan == nil }

    private var job: Job?
    // A build or update started elsewhere (tools/mng.py in a terminal, an AI): followed through tools/builder_jobs/shared.py
    @Published var externalSource: String?
    @Published var startedHere = true   // false for a job another program started: its end starts no game
    private var externalPid: pid_t = 0
    private var eventsPath: String?
    private var offset: UInt64 = 0
    private var pending = Data()
    private var watcher: Timer?
    private var follower: Timer?
    private let defaults = UserDefaults.standard

    init() {
        // No default: the old apps folder (~/Applications) and work folder settings are not taken over as a location.
        location = defaults.string(forKey: "location") ?? ""
        paths = defaults.stringArray(forKey: "paths") ?? []
        keysPath = defaults.string(forKey: "keys")
        NotificationCenter.default.addObserver(forName: .mngOpenFiles, object: nil, queue: .main) { [weak self] note in
            let urls = note.object as? [URL] ?? []
            Task { @MainActor in self?.open(urls) }
        }
        let pending = Delegate.pending; Delegate.pending = []
        watcher = Timer.scheduledTimer(withTimeInterval: 2, repeats: true) { [weak self] _ in
            Task { @MainActor in self?.lookForExternal() }
        }
        loadRememberedInstalled()   // the games of the last look at once; the look below brings them up to date
        readLauncherUpdateOutcome()   // an update that could not put the new Launcher in place says so
        Task { await runChecks(); await loadInstalled(); open(pending); if !paths.isEmpty { await classify() }; startLookingForNews() }
    }

    /// Files given to the app (open -a "MNG Launcher" <files>, or dropped on its icon): keys go to step 2, the rest to
    /// step 1, so a player's AI can start the Launcher with everything filled in. A code update is taken as one.
    func open(_ files: [URL]) {
        let urls = withoutCode(files)
        guard !urls.isEmpty else { return }
        let keys = urls.filter { $0.pathExtension.lowercased() == "keys" }
        if let k = keys.last { keysPath = k.path }
        let rest = urls.filter { $0.pathExtension.lowercased() != "keys" }
        if !rest.isEmpty { paths = rest.map { $0.path } }
        openBuild()   // files given to the app (open -a, the Dock): the steps they fill in
        save()
        Task { await classify() }
    }

    /// The pages besides building each game has (tools/builder/games.py PAGES, which the backend enforces;
    /// tests/test_launcher_pages.py checks the two agree). Ocarina of Time: Controls, Storage and Saves (user 2026-11-13).
    /// 诊断模式 was removed 2026-11-15: a quick App starts with every diagnostic itself (games/oot/app/launcher.m).
    static let gamePages: [String: [String]] = [
        "totk": ["settings", "mods", "controls", "storage", "saves"],
        "botw": ["settings", "mods", "controls", "storage", "saves"],
        "tk2": ["settings", "mods", "controls", "storage", "saves"],   // the Switch 1 game's pages (2026-12-12)
        "bw2": ["controls", "storage", "saves"],   // Settings and Mods once its panel has been checked in play (2026-12-16)
        "oot": ["mods", "controls", "storage", "saves"],   // Mods: 2026-12-04 (user: "做 12")
        "fefw": ["controls", "storage", "saves"],   // its settings are the game's own panel (key 1)
        "acnh": ["controls", "storage", "saves"],   // its settings are the game's own panel (key 1)
        "eow": ["controls", "storage", "saves"],   // its settings are the game's own panel (key 1)
        "odyssey": ["controls", "storage", "saves"],
        "xc3": ["controls", "storage", "saves"],   // its settings are the game's own panel (key 1)
        "mvdk": ["storage", "saves"],   // no keyboard_map.h of its own for the key test: no Controls page
        "wonder": ["storage", "saves"],
        "ssbu": ["storage", "saves"],   // none of the three has a keyboard_map.h of its own: no Controls page
        "ot0": ["storage", "saves"],
        "ori": ["storage", "saves"],
        "pokesv": ["storage", "saves"],   // no Controls page for the third batch (tools/builder/games.py says why for each)
        "pla": ["saves"],   // its shader cache is inside the app: no Storage page
        "by3": ["saves"],   // its app runs the game from the work folder: no Storage page (it would offer to move it)
        "alc": ["storage", "saves"],
        "lm3": ["controls", "storage", "saves"],   // key bindings since PR #2353
        "p5r": ["storage", "saves"],
        "mk8dx": ["controls", "storage", "saves"],   // Odyssey's runtime: its settings panel's key bindings
        "ark": ["controls", "storage", "saves"],
        "splr": ["controls", "storage", "saves"],   // its settings are the game's own panel (key 1)
        "jamboree": ["controls", "storage", "saves"],   // its settings are the game's own panel (key 1)
    ]
    static func pages(_ game: String?) -> [String] { game.flatMap { gamePages[$0] } ?? [] }
    /// The installed apps the pages besides building serve.
    var pageApps: [InstalledReport.App] { installed.filter { !Model.pages($0.game).isEmpty } }

    /// Where the last look at the installed games is kept, so the games page shows them at once (user 2026-11-12).
    private static let rememberedInstalled = Paths.support.appendingPathComponent("installed.json")

    /// The games of the last look that are still there; nothing when there was none (the page then waits for the look).
    private func loadRememberedInstalled() {
        guard let data = try? Data(contentsOf: Self.rememberedInstalled),
              let report = try? JSONDecoder().decode(InstalledReport.self, from: data) else { return }
        installed = report.apps.filter { FileManager.default.fileExists(atPath: $0.app) }
        installedLoaded = true
    }

    func loadInstalled() async {
        do {
            // the installed games are found by bundle ID (tools/builder_jobs/installed.py); the chosen app folder is looked in too
            let data = try await Job.collect(["apps"] + (outputDir.isEmpty ? [] : ["--apps-dir", outputDir]))
            installed = try JSONDecoder().decode(InstalledReport.self, from: data).apps
            installedError = nil
            try? FileManager.default.createDirectory(at: Paths.support, withIntermediateDirectories: true)
            try? data.write(to: Self.rememberedInstalled, options: .atomic)
        } catch {
            installedError = error.localizedDescription   // the games of the last look stay; the page says why this failed
        }
        installedLoaded = true
        readNews()
    }

    /// The newest MNG Launcher release the last look found (lookForNews; launcher_releases.check keeps it in
    /// update-check.json), when it is newer than this one, with its update notes when it published them (empty
    /// otherwise). Only a release has updates: a build from a checkout says nothing.
    static func newerLauncher(than own: String) -> (version: String, url: URL, notes: [WhatsNew.Item])? {
        guard Paths.isRelease,
              let data = try? Data(contentsOf: Paths.support.appendingPathComponent("sources/update-check.json")),
              let state = try? JSONSerialization.jsonObject(with: data) as? [String: Any],
              let found = state["launcher"] as? [String: Any], let version = found["version"] as? String,
              let url = URL(string: found["url"] as? String ?? ""), url.scheme == "https",
              launcherHosts.contains(url.host ?? ""),
              version.compare(own, options: .numeric) == .orderedDescending else { return nil }
        let notes = (found["notes"] as? [[String: String]] ?? []).compactMap { item -> WhatsNew.Item? in
            guard let zh = item["zh"], let en = item["en"] else { return nil }
            return WhatsNew.Item(en: en, zh: zh)
        }
        return (version, url, notes)
    }

    /// Where the label's click may go (launcher_releases.LAUNCHER_HOSTS, user 2026-11-18 "直接下载 DMG"): the disk image on
    /// GitHub, as the website's Download button links it, or the website; any other address opens nothing.
    static let launcherHosts: Set<String> = ["github.com", "mac-native-games.com", "www.mac-native-games.com"]

    private func save() {
        defaults.set(location, forKey: "location")
        defaults.set(paths, forKey: "paths")
        defaults.set(keysPath, forKey: "keys")
    }

    var plan: ClassifyReport.Plan? { report?.plan }
    var blocks: [String] {
        (plan?.blocks ?? []) + checks.filter { !$0.ok && $0.id != "disk" }.map { $0.text }
            + (plan?.game != nil && needsLocation ? [T.locationNeeded] : [])
    }
    var canBuild: Bool { !busy && plan?.game != nil && blocks.isEmpty }

    /// The app a build of the current plan writes, when it is already there.
    var existingApp: String? {
        guard let name = plan?.app_name else { return nil }
        if let app = installedAppForPlan { return app }
        guard !outputDir.isEmpty else { return nil }
        let path = (outputDir as NSString).appendingPathComponent(name + ".app")
        return FileManager.default.fileExists(atPath: path) ? path : nil
    }

    func add(_ urls: [URL]) {
        let new = withoutCode(urls).map { $0.path }.filter { !paths.contains($0) }
        guard !new.isEmpty else { return }
        paths += new
        save()
        Task { await classify() }
    }

    /// Choose Again: these files in place of the ones chosen before (the keys stay).
    func replace(_ files: [URL]) {
        let urls = withoutCode(files)
        guard !urls.isEmpty else { return }
        paths = urls.map { $0.path }; report = nil; classifyError = nil; openFonts = false
        save()
        Task { await classify() }
    }

    /// The files go; the keys stay, also a prod.keys that came in among the files (the plan found it there), which
    /// becomes step 2's keys (2026-11-17: an empty case's Build page lost the keys chosen with Tears of the Kingdom).
    func clear() {
        if keysPath == nil, let found = plan?.keys { keysPath = found }
        paths = []; report = nil; classifyError = nil; openFonts = false; save()
    }

    /// Step 2: the keys are chosen on their own and kept for every game (a path, never the file).
    /// 用开源字体: the plan is read again with the open-source fonts standing in for the missing system fonts.
    func useOpenFonts() {
        openFonts = true
        Task { await classify() }
    }

    func setKeys(_ url: URL?) {
        if let url, withoutCode([url]).isEmpty { return }
        keysPath = url?.path
        save()
        Task { await classify() }
    }

    /// Step 1 is done: the base game was found (a game card without a title ID in its name is told by the keys of
    /// step 2). Step 2 is done: the game needs no keys, or the keys open it.
    var gameReady: Bool {
        plan?.base != nil && (plan?.blocks ?? []).allSatisfy { (plan?.keys_problems ?? []).contains($0) || toolBlocks.contains($0) }
    }
    var keysReady: Bool { plan.map { !$0.needs_keys || ($0.keys != nil && $0.keys_problems.isEmpty) } ?? false }
    var macReady: Bool { checks.allSatisfy { $0.ok || $0.id == "disk" } && !checks.isEmpty }
    /// The plan's blocks about this Mac's tools for this game (Ocarina of Time's Metal compiler; the command line tools
    /// of a game the release's prebuilt programs do not cover): shown on page 3.
    var toolBlocks: [String] { plan?.tool_blocks ?? [] }
    func toolNeed(_ i: Int) -> String { (plan?.tool_needs ?? []).indices.contains(i) ? plan!.tool_needs![i] : "metal" }
    /// Apple's installer of the command line tools; the plan is read again when it ends.
    func installCommandLineTools() { run("/usr/bin/xcode-select", ["--install"]) }

    /// The Build page's three pages (user 2026-11-17: "每个步骤 一个页面"): 1 this Mac, 2 the files and keys, 3 the build.
    @Published var buildStep = 1
    /// A page opens when the ones before it are done; a running build keeps page 3.
    func canOpen(_ step: Int) -> Bool {
        if jobRunning { return step == 3 }
        return step == 1 || (macReady && (step == 2 || (gameReady && keysReady)))
    }
    /// The Build page for one game, from its case or its card's full update (user 2026-11-17: "点击空盒子 安装的时候 应该过去的
    /// 信息 清空"): the files chosen before go unless they are this game's; the keys stay (one for every game). A running
    /// build keeps its files.
    func buildGame(_ game: String) {
        if !jobRunning, plan?.game != game { clear() }
        buildFor = game
        openBuild()
    }

    /// The page the Build page opens on: this Mac's checks only when something is missing.
    func openBuild() {
        buildStep = jobRunning ? 3 : (macReady ? 2 : 1)
        page = "build"
        getNewestCode()
    }

    func classify() async {
        guard !paths.isEmpty else { report = nil; return }
        do {
            let data = try await Job.collect(["classify"] + paths + (keysPath.map { [$0] } ?? []) + (openFonts ? ["--open-fonts"] : []))
            report = try JSONDecoder().decode(ClassifyReport.self, from: data)
            classifyError = nil
        } catch {
            classifyError = error.localizedDescription
        }
    }

    func runChecks() async {
        do {
            let data = try await Job.collect(["checks", "--work", workRoot])
            checks = try JSONDecoder().decode(ChecksReport.self, from: data).checks
        } catch {
            checks = [ChecksReport.Check(id: "job", ok: false, text: error.localizedDescription, fix: nil, action: nil)]
        }
    }

    /// The fix of a check that a click can start: the developer tools' installer. Others show their command to copy.
    func fix(_ check: ChecksReport.Check) {
        switch check.action {
        case "install-clt":
            run("/usr/bin/xcode-select", ["--install"])
        default:
            if let fix = check.fix { NSPasteboard.general.clearContents(); NSPasteboard.general.setString(fix, forType: .string) }
        }
    }

    private func run(_ tool: String, _ args: [String]) {
        let p = Process()
        p.executableURL = URL(fileURLWithPath: tool)
        p.arguments = args
        let pipe = Pipe()
        p.standardOutput = pipe; p.standardError = pipe
        pipe.fileHandleForReading.readabilityHandler = { h in
            let text = String(decoding: h.availableData, as: UTF8.self)
            if text.isEmpty { h.readabilityHandler = nil; return }
            DispatchQueue.main.async { self.lines.append(contentsOf: text.split(separator: "\n").map(String.init)) }
        }
        p.terminationHandler = { _ in Task { @MainActor in await self.runChecks() } }
        try? p.run()
    }

    func build() {
        guard let plan, canBuild else { return }
        // an installed app of this game is built into where it is, with the work folder it records
        let installedApp = plan.game.flatMap { g in installed.first(where: { $0.game == g })?.app }
        updating = nil
        let quick = quickStart && Model.quickGames.contains(plan.game ?? "")
        start(BuildRequest(plan: plan, output_dir: outputDir, work_root: workRoot, platform: "macos", app: installedApp,
                           quick: quick ? true : nil))
    }
    /// The games a build can make quick: only the title's shaders, the rest translated at first use (user 2026-11-13).
    /// None in the players' download (user 2026-11-17: "launcher 里 用户版本 去掉 快速启动，包括 打包安装的 快速启动"): the
    /// Build page's switch and the card's button both read this, so neither shows there and no build asks for it. A
    /// Launcher made from a checkout keeps it for development and tests (CLAUDE.md: tests start quick), as tools/mng.py does.
    static var quickGames: Set<String> { Paths.isRelease ? [] : ["oot"] }

    /// 快速启动 of an installed app (its card; user 2026-11-15: after the game's pages, one function with the Build page's switch):
    /// the same quick request, so the app is made again with only the title's shaders, also when a new translator would
    /// otherwise need the full build. 补全着色器 on its card makes it full later.
    func quickStart(_ app: InstalledReport.App) {
        guard !busy, Model.quickGames.contains(app.game ?? "") else { return }
        updating = app.app
        start(BuildRequest(update: app.app, quick: true))
    }

    /// An installed app, without files: the fastest update that fits (express, else fast; the job refuses a full one).
    func update(_ app: InstalledReport.App) { update(path: app.app) }

    /// Only the shaders and pipelines the game's newest shared list adds (shader_update.py; user 2026-11-13).
    func updateShaders(_ app: InstalledReport.App) {
        guard !busy else { return }
        updating = app.app
        start(BuildRequest(update: app.app, shaders: true))
    }

    /// OoT Character Select with one click (the Mods page's offer; tools/builder_jobs/character_select.py): download,
    /// models from the player's game, the Mods page, main made again; the game is opened at the end, as after an update.
    func install(_ what: String, app: String) {
        guard !busy else { return }
        updating = app
        start(BuildRequest(app: app, install: what))
    }

    /// work: a folder the Storage page moved the work folder to; the update records it in the app.
    func update(path: String, work: String? = nil) {
        guard !busy else { return }
        updating = path
        start(BuildRequest(update: path, work: work))
    }

    private func start(_ request: BuildRequest) {
        startedHere = true
        let file = FileManager.default.temporaryDirectory.appendingPathComponent("mng-build-request.json")
        do {
            // the chosen location's app and build folders (an update of an installed app has none and needs none)
            for folder in [outputDir, workRoot] where !folder.isEmpty {
                try FileManager.default.createDirectory(atPath: folder, withIntermediateDirectories: true)
            }
            try JSONEncoder().encode(request).write(to: file)
        } catch {
            failure = nil; lines = [error.localizedDescription]; phase = .failed; return
        }
        phase = .building; stage = ""; stageText = ""; step = ""; fraction = 0; left = nil; elapsed = 0; lines = []; failure = nil
        stageNumber = nil; stepIndex = 0; stepsLast = nil; stepCount = nil; stepLeft = nil
        codeStep = nil; codeSeconds = 0
        // what the job says itself in its plan, which comes once it has the newest code
        kind = request.shaders == true ? "shaders" : request.install != nil ? "mod-install"
            : request.update.map { path in installed.first { $0.app == path }?.kind ?? "express" } ?? "full"
        do {
            job = try Job(["build", file.path], onLine: { [weak self] in self?.handle($0) },
                          ended: { [weak self] code in self?.ended(code) })
        } catch {
            lines = [error.localizedDescription]; phase = .failed
        }
    }

    func cancel() {
        if externalSource != nil, externalPid > 0 { kill(externalPid, SIGINT) } else { job?.cancel() }
        phase = .cancelling
    }

    /// The Mac's one job, when another program started it: its record (Builder/jobs/current.json) names its pid and its
    /// events file, which is read from the start and followed, so the window shows it as its own and can stop it.
    func lookForExternal() {
        guard job == nil, externalSource == nil, phase != .building, phase != .cancelling else { return }
        let jobs = Paths.support.appendingPathComponent("jobs")
        guard let data = try? Data(contentsOf: jobs.appendingPathComponent("current.json")),
              let r = try? JSONSerialization.jsonObject(with: data) as? [String: Any],
              let pid = r["pid"] as? Int, kill(pid_t(pid), 0) == 0,
              (r["source"] as? String) != Job.source else { return }
        externalPid = pid_t(pid); externalSource = r["source"] as? String ?? "?"; startedHere = false
        eventsPath = r["events"] as? String; offset = 0; pending = Data()
        updating = r["app"] as? String ?? externalSource
        phase = .building; stage = ""; stageText = ""; step = ""; fraction = 0; left = nil; elapsed = 0; lines = []
        stageNumber = nil; stepIndex = 0; stepsLast = nil; stepCount = nil; stepLeft = nil
        failure = nil; note = ""; codeStep = nil; codeSeconds = 0
        follower = Timer.scheduledTimer(withTimeInterval: 0.5, repeats: true) { [weak self] _ in
            Task { @MainActor in self?.readExternal() }
        }
    }

    private func readExternal() {
        guard let path = eventsPath else { return endExternal() }
        // the file becomes last.ndjson when the job ends: read what is left from there
        let last = (path as NSString).deletingLastPathComponent + "/last.ndjson"
        if let h = FileHandle(forReadingAtPath: path) ?? FileHandle(forReadingAtPath: last) {
            try? h.seek(toOffset: offset)
            let data = h.readDataToEndOfFile(); try? h.close()
            offset += UInt64(data.count); pending.append(data)
            while let nl = pending.firstIndex(of: 0x0A) {
                let line = String(decoding: pending[pending.startIndex..<nl], as: UTF8.self)
                pending.removeSubrange(pending.startIndex...nl)
                handle(line)
            }
        }
        if phase != .building && phase != .cancelling { return endExternal() }
        if kill(externalPid, 0) != 0 && !FileManager.default.fileExists(atPath: path) {
            phase = .failed; endExternal()   // gone without its done line
        }
    }

    private func endExternal() {
        follower?.invalidate(); follower = nil
        externalSource = nil; externalPid = 0; eventsPath = nil
        Task { await loadInstalled() }
    }

    private func handle(_ line: String) {
        guard let data = line.data(using: .utf8), let e = try? JSONDecoder().decode(BuildEvent.self, from: data) else {
            append(line); return
        }
        switch e.event {
        case "plan": measured = e.measured ?? false; appPath = e.app; kind = e.kind ?? "full"; stepsLast = e.steps_last; jobGameId = e.game
        case "stage":
            stage = T.stage(e.name ?? ""); stageText = e.text ?? ""; append("— " + (e.text ?? ""))
            if let i = e.index, let n = e.total { stageNumber = (i, n) }
        case "step": step = e.name ?? ""; stepIndex = e.index ?? stepIndex + 1; stepCount = nil; stepLeft = nil
        case "progress":
            fraction = e.fraction ?? fraction; left = e.left; measured = e.measured ?? measured
            if let seconds = e.elapsed { elapsed = codeSeconds + seconds }
            if let d = e.step_done, let t = e.step_total { stepCount = (d, t) } else { stepCount = nil }
            stepLeft = e.step_left
        case "log": append(e.text ?? "")
        case "code":
            codeStep = CodeNews.Step(state: e.state, done: e.done, total: e.total)
            codeSeconds = e.elapsed ?? codeSeconds; elapsed = codeSeconds
            if let number = e.number { codeNumbers.here = number }   // in use from now on
        case "cancelling": phase = .cancelling
        case "done":
            note = e.note ?? ""; codeStep = nil
            if e.ok == true {
                phase = .done; fraction = 1; appPath = e.app ?? appPath
                if startedHere { play() }   // a job started elsewhere ends without starting the game
                if startedHere && page == "build" {   // back to the games, this one in the middle; its files are done with
                    homeGame = jobGameId ?? plan?.game
                    buildFor = nil; clear(); buildStep = 1
                    page = "home"
                }
            } else {
                failure = e; phase = (e.cancelled ?? false) ? .cancelled : .failed
            }
        default: break
        }
    }

    private func append(_ line: String) {
        lines.append(line)
        if lines.count > 400 { lines.removeFirst(lines.count - 400) }
    }

    private func ended(_ code: Int32) {
        job = nil
        // The job ended without its 'done' line, which build_job.py always prints: something went wrong, so the game is
        // not started on a guess (after PR #2246, which started it here when the exit code was 0).
        if phase == .building || phase == .cancelling {
            phase = code == 0 ? .done : .failed
        }
        Task { await loadInstalled() }   // an app was made or updated: what it needs now
    }

    func play() {
        guard let app = appPath ?? existingApp else { return }
        NSWorkspace.shared.openApplication(at: URL(fileURLWithPath: app), configuration: .init())
    }

    func reveal(_ path: String?) {
        guard let path else { return }
        NSWorkspace.shared.activateFileViewerSelecting([URL(fileURLWithPath: path)])
    }
}
