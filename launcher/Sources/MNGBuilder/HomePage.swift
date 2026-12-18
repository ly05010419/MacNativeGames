import AppKit
import SwiftUI

/// The first page: every game MNG Launcher builds, as cards. A case shows its box cover downloaded from GameTDB on this
/// Mac, else its built app's picture (the icon its build made from the player's own files; the Launcher ships no game
/// art). A game already built opens its actions; a game not built yet shows a plus that goes to the Build page with
/// that game chosen (user 2026-11-12).
struct HomePage: View {
    @EnvironmentObject var model: Model
    @State private var chosen = HomePage.games[0]   // the case in the middle of the Cover Flow, by game (not by place:
                                                    // a game built moves forward and stays the chosen one)
    @State private var defaulted = false   // the first built game was chosen once, when the page first showed
    @State private var gamePage: String?   // the page a case's back opened (T.gamePages), shown under the Cover Flow
    @State private var launches = 0        // games started from a back: the Cover Flow grows the case over the stage
    /// How the middle case opens (user 2026-11-19: "盒子 翻转 改成 盒子 打开", "旧方案 保留 可以切换"): book (its cover swings
    /// open, the default) or turn (the whole case turns over, as before); MNG Launcher › Settings… (UsageStatsSettings).
    @AppStorage(CaseOpening.key) private var caseOpening = CaseOpening.book.rawValue
    /// The test values the maintainer's own controls set (CoverAddOn.testControls; user 2026-12-01: "开源 用户版 不要
    /// 三个测试按钮", "只能我自己调整 代码私有"): the stage's animations this many times slower, and the add-on's way of
    /// drawing the cases (CoverAddOn.swift), at first its start choice; MNG_TEST_3D sets it (self-tests). Without an add-on
    /// nothing sets them: normal speed, the cases flat. The release ignores them.
    @State private var slowMotion = 1
    @State private var threeD = Int(ProcessInfo.processInfo.environment["MNG_TEST_3D"] ?? "") ?? (coverAddOn?.startChoice ?? 0)
    /// The cases' GameTDB covers (GameCovers.swift): the page draws again when one arrives.
    @ObservedObject private var covers = GameCovers.shared
    /// An add-on's own picture arriving (CoverAddOn.picturePath): the pictures it prepares change.
    @ObservedObject private var addOnChanges = CoverAddOnChanges.shared

    static let games = GameCatalog.all

    /// The cases' order: the catalog's, the same as the iPhone's (user 2026-11-19: "顺序也一样"; until then the built
    /// games came first, user 2026-11-17, which put the cases in a different order on each device).
    @State private var filter = ShelfFilter.all
    @State private var query = ""
    @State private var searchPicked = false
    @State private var searchCursor = 0
    private var hasSelection: Bool { query.isEmpty || (searchPicked && order.contains(chosen)) }
    private var searchText: Binding<String> {
        Binding(get: { query }, set: { text in
            query = text
            searchPicked = false
            searchCursor = 0
            firstTile = 0
            gamePage = nil
            openRequest = nil
        })
    }
    @State private var showSupport = false
    @State private var destination: String?
    @State private var emptyTop: CGFloat = 0
    @State private var firstTile = 0
    @State private var openRequest: Int?
    @FocusState private var searching: Bool

    private func visitGame() {
        guard let game = destination else { return }
        destination = nil
        searchPicked = true
        let visible = order
        if !visible.contains(game) {
            // Rebuild the unfiltered shelf at the previously visible game, not at the destination.
            if !visible.isEmpty { chosen = selected }
            filter = .all
            query = ""
            openRequest = Self.games.firstIndex(of: game)
        } else {
            openRequest = visible.firstIndex(of: game)
        }
        searching = false
        gamePage = nil
        defaulted = true
    }
    private var order: [String] {
        filter.games(Self.games, installed: Set(model.installed.compactMap { $0.game }), matching: query)
    }
    /// Each case's picture, in the cases' order (the ones it has).
    private var picturePaths: [String] {
        order.compactMap { g in GameCard.coverPath(g, model.installed.first { $0.game == g }) }
    }
    private var selected: String { order.contains(chosen) ? chosen : (order.first ?? "") }
    private var center: Binding<Int> {
        let snapshot = order
        return Binding(get: {
            if !query.isEmpty && !searchPicked { return min(searchCursor, max(0, snapshot.count - 1)) }
            return snapshot.firstIndex(of: chosen) ?? 0
        }, set: {
            guard snapshot.indices.contains($0) else { return }
            if !query.isEmpty && !searchPicked { searchCursor = $0 }
            else { chosen = snapshot[$0] }
        })
    }

    /// The first built game is open when the page shows (user 2026-11-12: "启动 app 默认选中第一个游戏").
    private func chooseFirst() {
        let previous = model.returnCase
        model.returnCase = nil
        if let built = model.homeGame {   // a build just finished: its game in the middle
            filter = .all; query = ""; chosen = built; defaulted = true; model.homeGame = nil
            return
        }
        if let previous {
            filter = previous.filter
            query = previous.query
            firstTile = previous.firstTile
            chosen = previous.game
            searchPicked = true
            defaulted = true
            if !order.contains(chosen) { filter = .all; query = "" }
            return
        }
        guard !defaulted, model.installedLoaded else { return }
        guard let first = order.first(where: { g in model.installed.contains { $0.game == g } }) else { return }
        chosen = first
        defaulted = true
    }

    /// Add this game (under the middle case, and on the back of a game not built yet): the Build page with it chosen.
    private func open(_ game: String) {
        guard model.installedLoaded, !model.installed.contains(where: { $0.game == game }) else { return }
        model.returnCase = (game, filter, query, firstTile)
        model.buildGame(game)
    }

    /// Whose job a box at the bottom shows (its own line says what the job is doing): the updated app's game, else
    /// its file name (an app another program updates may not be in the list); a build's game from the Build page.
    private var jobGame: String {
        if let running = model.updating {
            return model.installed.first { $0.app == running }?.game.map(T.gameName)
                ?? (running as NSString).lastPathComponent
        }
        return model.plan?.game.map(T.gameName) ?? ""
    }

    var body: some View {
        ScrollView(.vertical, showsIndicators: false) {   // no scroll bar beside the stage (user 2026-11-18: "去掉 滚动条")
            VStack(alignment: .leading, spacing: 18) {
                HStack(spacing: 14) {
                    Image(nsImage: NSApp.applicationIconImage).resizable().frame(width: 56, height: 56)
                    VStack(alignment: .leading, spacing: 2) {
                        Text(T.windowName).font(.largeTitle.weight(.bold))
                        Text(T.homeSubtitle).foregroundStyle(.secondary)
                    }
                    Spacer()
                    // the terminal with an AI helper (TerminalTab.swift; user 2026-11-13)
                    Button { model.page = "terminal" } label: { Label(T.terminal, systemImage: "terminal") }
                    // no update button here any more (user 2026-11-21: "这个按钮 现在 多余了"): a newer MNG Launcher is
                    // offered by the 新功能 sheet's 更新, its progress at the window's bottom right (WhatsNew.swift)
                }
                HStack {
                    Picker("", selection: $filter) {
                        ForEach(ShelfFilter.allCases, id: \.self) { f in Text(f.title).tag(f) }
                    }.labelsHidden().pickerStyle(.segmented).fixedSize()
                    Button(T.s("Supported games", "支持游戏列表")) { showSupport = true }
                    Spacer()
                    HStack {
                        Image(systemName: "magnifyingglass").foregroundStyle(.secondary)
                        TextField(T.s("Search games", "搜索游戏"), text: searchText).textFieldStyle(.plain).focused($searching)
                        if !query.isEmpty {
                            Button { searchText.wrappedValue = "" } label: { Image(systemName: "xmark.circle.fill") }.buttonStyle(.plain)
                        }
                    }.padding(6).frame(width: 185).background(.quaternary, in: RoundedRectangle(cornerRadius: 7))
                }.sheet(isPresented: $showSupport, onDismiss: visitGame) {
                    SupportedGames { destination = $0 }
                }
                LauncherUpdateFailure()   // why the update did not happen, with the plain download
                // The games as the iPod classic's Cover Flow (user 2026-11-17): every one is reached by the arrows,
                // the arrow keys, a drag or a click on a side cover, at any window width
                let cases = order
                if cases.isEmpty {
                    ContentUnavailableView {
                        Label(T.s("No matching games", "没有符合条件的游戏"), systemImage: "magnifyingglass")
                    } actions: {
                        Button(T.s("Reset filters", "清除筛选")) { filter = .all; query = "" }
                    }
                    .frame(maxWidth: .infinity)
                    .containerRelativeFrame(.vertical) { height, _ in max(160, height - emptyTop - 24) }
                    .onGeometryChange(for: CGFloat.self) { proxy in
                        proxy.frame(in: .named("libraryContents")).minY
                    } action: { emptyTop = $0 }
                } else {
                    // no arrow buttons (user 2026-11-19: "mac 左右箭头去掉"): the arrow keys, a drag, a click on a side case,
                    // the trackpad's swipe and the mouse wheel move the cases
                    CoverFlow(count: cases.count, index: center, launches: launches, name: { T.gameName(cases[$0]) },
                              arrows: false, opening: CaseOpening(rawValue: caseOpening) ?? .book,
                              inside: { i in
                                  let game = cases[i]
                                  return CoverImages.shared.cover(at: GameCard.coverPath(game, model.installed.first { $0.game == game }))?.picture
                              },
                              cartridge: { i in model.installed.contains { $0.game == cases[i] } },   // built: its cartridge
                              slow: Paths.isRelease ? 1 : Double(slowMotion),
                              openRequest: $openRequest, firstTile: $firstTile, hasSelection: hasSelection,
                              selectResult: { i in chosen = cases[i]; searchPicked = true }, focusOnAppear: !searching) { i in
                        let game = cases[i]
                        GameCard(game: game, app: model.installed.first { $0.game == game }, loading: !model.installedLoaded,
                                 selected: false, cover: true, tap: {})
                    } spine: { i in
                        CaseSpine(game: cases[i])
                    } back: { i, live in
                        // the case turned over (scheme A, user 2026-11-17): the game's actions on its back
                        let game = cases[i]
                        CaseBack(title: T.gameName(game)) {
                            if let app = model.installed.first(where: { $0.game == game }) {
                                GameActions(app: app, section: $gamePage, live: live) { launches += 1 }.id(app.app)
                            } else {
                                EmptyBack(ready: model.installedLoaded, live: live) { open(game) }
                            }
                        }
                    } detail: { i, live in
                        // the case opened over the stage ("左边是封面 右边现在的 按钮"): the same actions, laid out wide
                        let game = cases[i]
                        if let app = model.installed.first(where: { $0.game == game }) {
                            GameActions(app: app, section: $gamePage, live: live, wide: true) { launches += 1 }.id(app.app)
                        } else {
                            EmptyBack(ready: model.installedLoaded, live: live, wide: true, name: T.gameName(game)) { open(game) }
                        }
                    }
                    .id(cases)
                    .id(query)
                    .overlay(alignment: .bottomTrailing) {   // the maintainer's test controls (CoverAddOn.testControls)
                        // a Launcher built here with the private add-on only, never the release players get (user
                        // 2026-11-19: "龟速模式 按钮 只能我 开发版 看到 用户 不能看到"); the open-source one has none
                        if !Paths.isRelease, let controls = coverAddOn?.testControls(choice: $threeD, slowMotion: $slowMotion) {
                            controls.padding(12)
                        }
                    }
                    // the release draws its add-on's choice (CoverAddOn.swift), flat where the add-on has nothing; a test
                    // build follows its controls
                    .environment(\.coverAddOnChoice, Paths.isRelease ? coverAddOn?.releaseChoice : (coverAddOn == nil ? nil : threeD))
                    .task {   // TEST BUILD ONLY: MNG_TEST_STEP=<seconds> moves the cases on by one that often
                        guard let step = Double(ProcessInfo.processInfo.environment["MNG_TEST_STEP"] ?? "") else { return }
                        // MNG_TEST_STEP_COUNT: among the first so many only
                        let span = min(order.count, Int(ProcessInfo.processInfo.environment["MNG_TEST_STEP_COUNT"] ?? "") ?? order.count)
                        while !Task.isCancelled {
                            try? await Task.sleep(for: .seconds(step))
                            let i = order.firstIndex(of: selected) ?? 0
                            chosen = order[(i + 1) % max(1, span)]
                            CoverFlowTrace.note("test step: middle case " + chosen)
                        }
                    }
                    // the middle case's name under the stage, as the iPod writes it under the cover, back where it was until
                    // 2026-11-19 (user 2026-12-11: "游戏名称 放下面 原来的地方 显示switch1 或者 2": the band says Switch 1 or 2,
                    // CaseHeader); no platforms (2026-11-19: "去掉 下面这个说明"), no add button ("这个按钮 去掉 不是盒子里的":
                    // the opened case has its own)
                    Text(T.gameName(selected)).font(.title2.weight(.semibold))
                        .opacity(hasSelection ? 1 : 0).accessibilityHidden(!hasSelection)
                        .lineLimit(1).minimumScaleFactor(0.6)
                        .frame(maxWidth: .infinity)
                }
                if let error = model.installedError {
                    Label(T.appsScanFailed(error), systemImage: "exclamationmark.triangle").foregroundStyle(.orange)
                        .textSelection(.enabled)
                }
                let shown = model.installed.first(where: { hasSelection && $0.game == selected })
                // a page the back opened (按键, 存储…): too big for a case, so under it; pressed again or ✕, it closes
                if let app = shown, let id = gamePage, model.pageApps.contains(where: { $0.app == app.app }) {
                    GroupBox {
                        VStack(alignment: .leading, spacing: 10) {
                            HStack {
                                Text(T.gamePages.first { $0.0 == id }?.1 ?? id).font(.title3.weight(.semibold))
                                Spacer()
                                Button { gamePage = nil } label: { Image(systemName: "xmark.circle.fill").font(.title3) }
                                    .buttonStyle(.plain).foregroundStyle(.secondary)
                            }
                            GamePage(id: id, app: app.app)
                        }
                        .frame(maxWidth: .infinity, alignment: .leading).padding(6)
                    }
                    .id(app.app + id)
                }
                // this game's update, started from its back: its progress and Cancel under the Cover Flow
                if let app = shown, model.updating == app.app {
                    GroupBox { ActionSection(updateOnly: true).frame(maxWidth: .infinity, alignment: .leading).padding(6) }
                }
                // an update running for another game, or one another program started: its progress shows here too, until
                // it ends well or is cancelled (the game opened, or the player chose so); a failure stays, with its log
                if let running = model.updating, running != shown?.app, model.phase != .done, model.phase != .cancelled {
                    GroupBox {
                        VStack(alignment: .leading, spacing: 10) { Text(jobGame).font(.title3.weight(.semibold)); ActionSection(updateOnly: true) }
                            .frame(maxWidth: .infinity, alignment: .leading).padding(6)
                    }
                }
                // a build from the Build page: after 返回 its progress and its Cancel show here too (else greyed buttons, no word why)
                if model.updating == nil, model.jobRunning {
                    GroupBox {
                        VStack(alignment: .leading, spacing: 10) { Text(jobGame).font(.title3.weight(.semibold)); ActionSection() }
                            .frame(maxWidth: .infinity, alignment: .leading).padding(6)
                    }
                }
            }
            .padding(24)
            .coordinateSpace(name: "libraryContents")
        }
        .onAppear(perform: chooseFirst)
        .onChange(of: selected) { gamePage = nil }   // another game in the middle: its own pages start closed
        .onChange(of: model.installed) { chooseFirst() }
        // every built game's switches read before its case opens (GameCardState.preload): the middle case's first
        .task(id: model.installed.map(\.app)) {
            let middle = model.installed.first { $0.game == selected }.map { [$0.app] } ?? []
            await GameCardState.preload(middle + model.installed.map(\.app))
        }
        .task(id: selected) {
            if let app = model.installed.first(where: { $0.game == selected })?.app { await GameCardState.preload([app]) }
        }
        // what an add-on draws, made ahead, the middle case first (user 2026-11-19: "不能都提前准备好吗？"); again when a
        // picture changes (a game built)
        // the cases' covers from GameTDB, the middle case first then outwards, one download at a time (GameCovers)
        .task { covers.fetch(CaseOrder.outwards(order, from: order.firstIndex(of: selected) ?? 0)) }
        .task(id: picturePaths) {
            coverAddOn?.prepare(CaseOrder.outwards(picturePaths, from: order.firstIndex(of: selected) ?? 0))
        }
        .onChange(of: model.installedLoaded) { chooseFirst() }
    }
}

struct GameCard: View {
    let game: String
    let app: InstalledReport.App?
    let loading: Bool
    let selected: Bool
    /// A case's front in the Cover Flow: the red band and the picture (the name is written under the middle case).
    var cover = false
    let tap: () -> Void

    /// The icon file of each app, read from its Info.plist once (again when the Info.plist changes): a case is drawn on
    /// every frame of a swipe (user 2026-11-19, "mac 也要这样优化吗" "改").
    @MainActor private static var iconPaths: [String: (stamp: Date?, path: String)] = [:]
    @ObservedObject private var covers = GameCovers.shared   // a cover that arrives redraws the case
    @ObservedObject private var addOnChanges = CoverAddOnChanges.shared   // so does an add-on's picture

    private var picturePath: String? { Self.coverPath(game, app) }

    /// The case's picture: an add-on's own picture of the game when it has one (CoverAddOn.picturePath; the open-source
    /// Launcher has no add-on), else its box cover from GameTDB, downloaded on this Mac (user 2026-12-02: "用 网上找图的
    /// 开源方案" → GameTDB; GameCovers.swift), else its built app's icon, which its build made from the player's own game
    /// files; else a plain case. No game's art is in the repository or the app (user 2026-12-01: "开源部分 不要有侵权资源",
    /// "封面用玩家自己的游戏文件"; until then the official key art, fetched into every Launcher).
    @MainActor static func coverPath(_ game: String, _ app: InstalledReport.App?) -> String? {
        coverAddOn?.picturePath(game: game) ?? GameCovers.shared.path(game) ?? picturePath(of: app)
    }

    /// Where across the picture the front is cut: the add-on's place while the case shows the add-on's own picture,
    /// else the middle (a GameTDB cover, an app's icon).
    @MainActor static func coverCenter(_ game: String, _ path: String?) -> CGFloat {
        guard let path, let addOn = coverAddOn, addOn.picturePath(game: game) == path else { return 0.5 }
        return addOn.pictureCenter(game: game) ?? 0.5
    }

    /// The icon file of a built game's app (the opened case's inside shows it too: HomePage, CaseDetail's `inside`).
    static func picturePath(of app: InstalledReport.App?) -> String? {
        guard let app else { return nil }
        // the icon the app's Info.plist names (Odyssey: OdysseyIcon, Animal Crossing: AnimalCrossingIcon), else AppIcon
        // (2026-11-18: Odyssey's case showed no picture, the Launcher looked only for AppIcon.icns)
        let bundle = URL(fileURLWithPath: app.app)
        let plist = bundle.appendingPathComponent("Contents/Info.plist")
        let stamp = (try? FileManager.default.attributesOfItem(atPath: plist.path))?[.modificationDate] as? Date
        if let known = Self.iconPaths[app.app], known.stamp == stamp { return known.path }
        let info = NSDictionary(contentsOf: plist)
        let name = (info?["CFBundleIconFile"] as? String).flatMap { $0.isEmpty ? nil : $0 } ?? "AppIcon"
        let file = (name as NSString).pathExtension.isEmpty ? name + ".icns" : name
        let path = bundle.appendingPathComponent("Contents/Resources").appendingPathComponent(file).path
        Self.iconPaths[app.app] = (stamp, path)
        return path
    }

    /// The picture decoded once and its blurred backdrop made once (CoverArt.swift CoverImages, shared with the iPhone).
    private var art: CoverImages.Cover? { CoverImages.shared.cover(at: picturePath) }
    private var picture: NSImage? { art?.picture }

    var body: some View {
        if cover { coverBody } else { cardBody }
    }

    /// The picture on a case's front in the Cover Flow (CoverFlow handles the clicks: it knows which case is where); the
    /// front itself is CoverArt.swift's CoverFront, shared with the iPhone / iPad Launcher.
    private var coverBody: some View {
        let art = art
        return CoverFront(game: game, picture: art?.picture, picturePath: art?.path, center: Self.coverCenter(game, art?.path)) {
            ZStack {
                if loading {
                    ProgressView().controlSize(.small).tint(.white)
                } else {
                    VStack(spacing: 10) {
                        Image(systemName: "plus").font(.system(size: 36, weight: .semibold)).foregroundStyle(.white)
                            .frame(width: 76, height: 76).background(.white.opacity(0.22), in: Circle())
                        Text(T.gameName(game)).font(.callout.weight(.semibold)).foregroundStyle(.white)
                            .multilineTextAlignment(.center).padding(.horizontal, 12)
                    }
                }
            }
        }
    }

    private var cardBody: some View {
        Button(action: tap) {
            // The text sets the card's size; the picture sits behind it so a wide picture can't widen the card.
            VStack(alignment: .leading, spacing: 4) {
                Text(T.gamePlatforms(game)).font(.caption2.weight(.medium)).foregroundStyle(.white.opacity(0.85))
                Text(T.gameName(game)).font(.title3.weight(.semibold)).foregroundStyle(.white)
                Spacer()
                if loading {
                    Spacer()
                    HStack(spacing: 8) {
                        ProgressView().controlSize(.small).tint(.white)
                        Text(T.findingApps).font(.callout.weight(.medium)).foregroundStyle(.white)
                    }
                } else if app == nil {
                    HStack { Spacer()
                        Image(systemName: "plus").font(.system(size: 40, weight: .semibold)).foregroundStyle(.white)
                            .frame(width: 84, height: 84).background(.white.opacity(0.22), in: Circle())
                        Spacer() }
                    Spacer()
                    Text(T.addGame).font(.callout.weight(.medium)).foregroundStyle(.white)
                } else if app != nil {
                    HStack(alignment: .bottom) {
                        Spacer()
                        Image(systemName: "chevron.right").font(.caption.weight(.bold)).foregroundStyle(.black)
                            .frame(width: 26, height: 26).background(.white.opacity(0.9), in: Circle())
                    }
                }
            }
            .padding(16)
            .frame(width: 230, height: 300, alignment: .topLeading)
            .background {
                ZStack {
                    if let picture {
                        Image(nsImage: picture).resizable().scaledToFill()
                    } else {
                        LinearGradient(colors: T.gameColors(game), startPoint: .topLeading, endPoint: .bottomTrailing)
                    }
                    LinearGradient(colors: [.black.opacity(0.55), .clear], startPoint: .top, endPoint: .center)
                }
            }
            .clipShape(RoundedRectangle(cornerRadius: 18, style: .continuous))
            .overlay(RoundedRectangle(cornerRadius: 18, style: .continuous)
                .stroke(selected ? Color.accentColor : .clear, lineWidth: 3))
            .contentShape(RoundedRectangle(cornerRadius: 18, style: .continuous))
            .shadow(color: .black.opacity(0.18), radius: 8, y: 4)
        }
        .buttonStyle(.plain)
        .help(loading ? T.findingApps : app == nil ? T.addGameHelp(T.gameName(game)) : app!.app)
    }
}

/// What can be done with a built game: the fastest update that fits (or a full build), its pages; the update's progress.
/// What a built game's case back shows, kept per app (scheme A, user 2026-11-17): the Cover Flow draws the back, its
/// reflection, and lays the live one on top, three views that must show the same start status, switches and check.
@MainActor final class GameCardState: ObservableObject {
    private static var cards: [String: GameCardState] = [:]
    static func of(_ app: String) -> GameCardState {
        if let card = cards[app] { return card }
        let card = GameCardState()
        cards[app] = card
        return card
    }
    @Published var gpu = "checking"   // MetalFX frame interpolation on this GPU (Tears of the Kingdom, Breath of the Wild)
    @Published var starting = false
    @Published var startStatus = ""
    @Published var saver: GameActions.MemorySaver?         // 开启省内存模式 (tools/builder_jobs/memory_saver.py)
    @Published var diagnostics: GameActions.MemorySaver?   // 诊断模式 (the same module, its 'diagnostics' switch)
    @Published var saverNote = ""
    private(set) var loaded = false   // the switches were read once
    private var loading: Task<Void, Never>?

    /// Reads the card's switches (tools/builder_jobs memory_saver.py; one Python process each), one read at a time.
    /// Done before the case opens (preload): user 2026-11-19, "mac 第一次打开 这些按钮在动 而且卡，第二次 就好了": read
    /// as the case opened, the two processes ran during the opening animation and the switches appeared when they
    /// answered, pushing the buttons under them down.
    func loadSwitches(_ app: String) async {
        if let loading { await loading.value; return }
        let task = Task { @MainActor in
            do {
                saver = try await TabClient.decode(GameActions.MemorySaver.self, "storage", "memory_saver", app: app)
                diagnostics = try await TabClient.decode(GameActions.MemorySaver.self, "storage", "diagnostics", app: app)
                saverNote = ""
            } catch { saverNote = error.localizedDescription }
            loaded = true
        }
        loading = task
        await task.value
        loading = nil
    }

    /// The switches of these apps, read one after the other in the background (the home page, once the list is there,
    /// and the case that comes to the middle), so every case opens with its buttons where they stay.
    static func preload(_ apps: [String]) async {
        for app in apps where !of(app).loaded {
            await of(app).loadSwitches(app)
        }
    }
}

/// A built game's actions, on its case's back (scheme A): start, the switches, its update, the shader check, and the
/// buttons of its pages, which open under the Cover Flow (`section`).
struct GameActions: View {
    @EnvironmentObject var model: Model
    let app: InstalledReport.App
    @Binding var section: String?   // the game page open under the Cover Flow (T.gamePages), none at first
    /// The back laid on top, which takes clicks and Return; the Cover Flow's drawn copies only show the same state.
    let live: Bool
    let started: () -> Void   // the game is being started: its case grows over the stage (CoverFlow.launches)
    @ObservedObject private var state: GameCardState

    /// Laid out for the case opened over the stage (CaseDetail): the game's name and platforms on top, larger type and
    /// controls, the pages in one row; on the case's back (false) small, in one narrow column.
    let wide: Bool
    /// Every button the column's whole width, so their edges line up (user 2026-11-19: "按钮 居然 不整齐 不居中", in the
    /// opened case's tray, one case wide): opened, the column is at most `column` wide (user 2026-11-17: "按钮 不要 无限长"),
    /// at the left like the text ("极速更新 不要居中了"; the start alone sits bottom right, as wide); on the narrow back,
    /// its whole width.
    private var buttonWidth: CGFloat { .infinity }
    static let column: CGFloat = 300

    init(app: InstalledReport.App, section: Binding<String?>, live: Bool, wide: Bool = false, started: @escaping () -> Void = {}) {
        self.app = app
        self._section = section
        self.live = live
        self.wide = wide
        self.started = started
        self._state = ObservedObject(wrappedValue: GameCardState.of(app.app))
    }

    private var gpu: String { get { state.gpu } nonmutating set { state.gpu = newValue } }
    private var starting: Bool { get { state.starting } nonmutating set { state.starting = newValue } }
    private var startStatus: String { get { state.startStatus } nonmutating set { state.startStatus = newValue } }
    private var saver: MemorySaver? { get { state.saver } nonmutating set { state.saver = newValue } }
    private var diagnostics: MemorySaver? { get { state.diagnostics } nonmutating set { state.diagnostics = newValue } }
    private var saverNote: String { get { state.saverNote } nonmutating set { state.saverNote = newValue } }

    /// A card switch's state (memory_saver.py state): the game reads its file at its next start.
    struct MemorySaver: Decodable { let available: Bool; let on: Bool; let file: String; let unknown_word: String? }

    /// The switches, as the game will read them at its next start (their files next to its controls.txt): normally read
    /// before the case opens (GameCardState.preload); read now if not yet. The opened case reads them again once its
    /// opening animation is over (a switch may have changed elsewhere): no process during the animation, nothing moves.
    private func loadSaver() async {
        if !state.loaded { await state.loadSwitches(app.app); return }
        guard live else { return }
        try? await Task.sleep(for: .milliseconds(800))
        guard !Task.isCancelled else { return }
        await state.loadSwitches(app.app)
    }
    private func setSaver(_ on: Bool) {
        Task {
            do {
                saver = try await TabClient.decode(MemorySaver.self, "storage", "set_memory_saver", app: app.app, args: ["on": on])
                saverNote = T.memorySaverNext
            } catch { saverNote = error.localizedDescription; await loadSaver() }
        }
    }
    private func setDiagnostics(_ on: Bool) {
        Task {
            do {
                diagnostics = try await TabClient.decode(MemorySaver.self, "storage", "set_diagnostics", app: app.app, args: ["on": on])
                saverNote = T.memorySaverNext
            } catch { saverNote = error.localizedDescription; await loadSaver() }
        }
    }

    /// Tears of the Kingdom and Breath of the Wild start through the Settings page's Play (tab_settings.play): the choices
    /// only Play passes (the 16x ground) go with it, and interpolation waits for the GPU check. The others open as apps.
    private var startsWithSettings: Bool { Model.pages(app.game).contains("settings") }

    /// The big green start (user 2026-11-12); Return on the turned-over case. Opened, it sits in the bottom-right corner
    /// (user 2026-11-17: "启动游戏按钮 放在 黑色背景 右下角"); on the narrow back, first under the version.
    private var startButton: some View {
        Button(action: start) {
            Label(T.startGame, systemImage: "play.fill").font((wide ? Font.title3 : .callout).weight(.semibold))
                .frame(maxWidth: buttonWidth).padding(.vertical, wide ? 4 : 0)
        }
        .frame(maxWidth: wide ? Self.column : .infinity)
        .buttonStyle(.borderedProminent).tint(.green).controlSize(.large)
        .disabled(starting || (model.jobRunning && model.updating == app.app))
        .keyboardShortcut(live ? KeyboardShortcut.defaultAction : nil)
    }

    var body: some View {
        Group {
            if wide {   // the opened case: its details from the top, the start in the bottom-right corner
                VStack(alignment: .trailing, spacing: 8) {
                    ScrollView(.vertical, showsIndicators: false) { details }
                    if !startStatus.isEmpty { Text(startStatus).font(.caption).foregroundStyle(.secondary) }
                    startButton
                }
            } else {    // a case's back is small (232 x 375 before its 8%): one column, scrolling if a reason is long
                ScrollView(.vertical, showsIndicators: false) { details }
            }
        }
        .task {
            // read once, after the opening animation (a Python process; only the start uses it)
            guard live, startsWithSettings, gpu == "checking" else { return }
            try? await Task.sleep(for: .milliseconds(800))
            guard !Task.isCancelled else { return }
            struct Probe: Decodable { let gpu: String }
            gpu = (try? await TabClient.decode(Probe.self, "settings", "probe", app: app.app).gpu) ?? "unknown"
        }
        .task(id: app.app) { await loadSaver() }   // the backend says which games have the switch (memory_saver.GAMES)
    }

    private var details: some View {
            VStack(alignment: .leading, spacing: wide ? 12 : 7) {
                if wide {   // the opened case: the game's name and platforms over its actions
                    VStack(alignment: .leading, spacing: 6) {
                        Text(T.gameName(app.game ?? "")).font(.title.weight(.bold)).padding(.trailing, 40)
                        HStack(spacing: 6) {
                            ForEach(T.gamePlatforms(app.game ?? "").components(separatedBy: " · "), id: \.self) { p in
                                Text(p).font(.caption).foregroundStyle(.secondary)
                                    .padding(.horizontal, 8).padding(.vertical, 2).background(.white.opacity(0.1), in: Capsule())
                            }
                        }
                    }
                }
                VStack(alignment: .leading, spacing: 2) {
                    Text("\(app.name) \(T.version(app.version))").font((wide ? Font.callout : .caption).weight(.semibold)).lineLimit(2)
                        .help(app.commit.map { app.app + "\n" + T.s("Built from ", "构建自 ") + $0.prefix(8) } ?? app.app)   // where the app is, and its source
                    Text(T.kind(app.kind)).font((wide ? Font.callout : .caption2).weight(.semibold))
                        .foregroundStyle(app.kind == "express" || app.kind == "fast" ? .green : .secondary)
                    if app.kind != "express" { Text(app.reason).font(wide ? .caption : .caption2).foregroundStyle(.secondary).lineLimit(4) }
                }
                if !wide {   // the start, first on the narrow back (opened: the bottom-right corner, body)
                    startButton
                    if !startStatus.isEmpty { Text(startStatus).font(.caption2).foregroundStyle(.secondary) }
                }
                // under the start, any time, game running or not: it counts from the game's next start (user 2026-11-16)
                if let saver, saver.available {
                    Toggle(T.memorySaver, isOn: Binding(get: { saver.on }, set: { setSaver($0) }))
                        .help(T.memorySaverHelp)
                    if let w = saver.unknown_word { Text(T.memorySaverUnknown(w)).font(.caption2).foregroundStyle(.orange) }
                }
                // user 2026-11-16: "诊断模式 也改成 CheckBox"; not in the players' download (user 2026-11-17: "正式下载版
                // 也去掉 诊断模式"), except while it is still on from an earlier Launcher, so it can be turned off
                if let diagnostics, diagnostics.available, !Paths.isRelease || diagnostics.on {
                    Toggle(T.diagnostics, isOn: Binding(get: { diagnostics.on }, set: { setDiagnostics($0) }))
                        .help(T.diagnosticsHelp)
                }
                if !saverNote.isEmpty { Text(saverNote).font(.caption2).foregroundStyle(.secondary) }
                // One button named after the update this app can have (user 2026-11-12): express, fast, or a full build
                // from its game files (the build page, this game chosen).
                let busy = model.phase == .building || model.phase == .cancelling
                switch app.kind {
                case "express", "fast":
                    // blue only when it brings something new (user 2026-12-08: "极速更新 这个按钮 总是蓝色，要求 只有需要更新的时候
                    // 显示蓝色 比如 laungcher 更新了"): an App built from this Launcher's source has a plain button, still usable
                    let update = Button { model.update(app) } label: { Text(T.updateButton(app.kind)).frame(maxWidth: buttonWidth) }
                    if app.current == true {
                        update.buttonStyle(.bordered).disabled(busy)
                    } else {
                        update.buttonStyle(.borderedProminent).disabled(busy)
                    }
                case "full":
                    Button { if let g = app.game { model.buildGame(g) } } label: { Text(T.updateButton(app.kind)).frame(maxWidth: buttonWidth) }
                        .buttonStyle(.borderedProminent).disabled(busy)
                default:
                    EmptyView()   // the reason above says why it cannot be updated now
                }
                if app.shaders == "title" {   // a quick app: the rest of its shaders, made while it is not played (user 2026-11-13)
                    Button { model.updateShaders(app) } label: { Text(T.fillShaders).frame(maxWidth: buttonWidth) }
                        .buttonStyle(.borderedProminent).disabled(busy)
                    Text(T.quickApp).font(.caption2).foregroundStyle(.secondary)
                }
                // No 检查着色器 (Check shaders) here (user 2026-11-22: "launcher里 把 检查着色器 按钮去掉").
                if model.pageApps.contains(where: { $0.app == app.app }) {   // the pages serve these games only
                    // three a row: the opened case's tray is one case wide (user 2026-11-19, "快…" cut off in six)
                    LazyVGrid(columns: Array(repeating: GridItem(.flexible(), spacing: 5), count: 3), spacing: wide ? 8 : 5) {
                        ForEach(T.gamePages.filter { Model.pages(app.game).contains($0.0) }, id: \.0) { id, label in
                            // under the Cover Flow, not a page of its own (user 2026-11-12); pressed again, it closes
                            Button { section = section == id ? nil : id } label: { Text(label).frame(maxWidth: .infinity) }
                                .buttonStyle(.bordered).tint(section == id ? .accentColor : nil)
                        }
                        if Model.quickGames.contains(app.game ?? "") {   // 快速启动, after the game's pages (user 2026-11-15)
                            Button { model.quickStart(app) } label: { Text(T.quickStart).frame(maxWidth: .infinity) }
                                .buttonStyle(.bordered).help(T.quickStartHelp)
                                .disabled(model.phase == .building || model.phase == .cancelling)
                        }
                    }
                }
            }
            .controlSize(wide ? .regular : .small)
            .frame(maxWidth: wide ? Self.column : .infinity, alignment: .leading)   // one column, every button as wide
            .frame(maxWidth: .infinity, alignment: .leading)
    }

    private func start() {
        starting = true; startStatus = T.starting
        started()
        if !startsWithSettings {
            NSWorkspace.shared.openApplication(at: URL(fileURLWithPath: app.app), configuration: .init()) { _, error in
                Task { @MainActor in startStatus = error?.localizedDescription ?? T.startedApp; starting = false }
            }
            return
        }
        struct Played: Decodable { let ok: Bool; let reason: String; let detail: String; let held: [String] }
        Task {
            do {
                let r = try await TabClient.decode(Played.self, "settings", "play", app: app.app, args: ["gpu": gpu])
                startStatus = r.ok ? (r.held.isEmpty ? T.started : T.startedWithout(r.held))
                                   : [r.reason, r.detail].filter { !$0.isEmpty }.joined(separator: " ")
            } catch { startStatus = error.localizedDescription }
            starting = false
        }
    }
}

/// The back of a game not built yet (scheme A): the Build page's three steps, and the button that opens it.
private struct EmptyBack: View {
    let ready: Bool          // the installed apps were scanned: the game is known to be missing
    let live: Bool           // the back on top: Return adds the game
    var wide = false         // the case opened over the stage: its name on top, larger type (GameActions.wide)
    var name = ""
    let add: () -> Void

    var body: some View {
        VStack(alignment: .leading, spacing: wide ? 14 : 8) {
            if wide { Text(name).font(.title.weight(.bold)).padding(.trailing, 40) }
            Text(T.notBuiltYet).font((wide ? Font.body : .caption).weight(.semibold))
            ForEach(Array([T.page1, T.page2, T.page3].enumerated()), id: \.offset) { n, step in
                Label { Text(step).font(wide ? .body : .caption) } icon: { Image(systemName: "\(n + 1).circle.fill").foregroundStyle(.secondary) }
            }
            Button(action: add) { Label(T.addGame, systemImage: "plus").font((wide ? Font.title3 : .callout).weight(.semibold)).frame(maxWidth: wide ? 200 : .infinity) }
                .buttonStyle(.borderedProminent).controlSize(.large).padding(.top, 4)
                .disabled(!ready)
                .keyboardShortcut(live ? KeyboardShortcut.defaultAction : nil)
        }
    }
}

/// One of a built game's pages, shown under its buttons; each asks tools/builder_jobs about this app.
struct GamePage: View {
    let id: String
    let app: String

    var body: some View {
        switch id {
        case "settings": SettingsPage(app: app)
        case "mods": ModsPage(app: app)
        case "controls": ControlsPage(app: app)
        case "storage": StoragePage(app: app)
        default: SavesPage(app: app)
        }
    }
}
