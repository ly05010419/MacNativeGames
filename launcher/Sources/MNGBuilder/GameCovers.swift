import Combine
import Foundation

/// The cases' GameTDB covers on this Mac (CoverDownload.swift; user 2026-12-02: "用 网上找图的 开源方案" → GameTDB): a
/// case shows its cover once downloaded, else its built app's icon, else it is plain (GameCard.coverPath). Downloads run
/// one at a time in the background, the middle case first; a case redraws when its cover arrives (`arrived`).
@MainActor
final class GameCovers: ObservableObject {
    static let shared = GameCovers(cache: CoverCache(folder: folder))

    /// Counts the covers written this session: the cases observing it draw again.
    @Published private(set) var arrived = 0

    private let cache: CoverCache
    private var known: [String: String?] = [:]   // game → its cover file, looked up once
    private var queue: [String] = []
    private var asked: Set<String> = []   // this session: a failed download waits for the next launch
    private var running = false

    init(cache: CoverCache) { self.cache = cache }

    /// ~/Library/Caches/<the Launcher's bundle id>/covers (MNG_HOME: the tests, as UsageStats.dir).
    nonisolated static var folder: URL {
        if let home = ProcessInfo.processInfo.environment["MNG_HOME"], !home.isEmpty {
            return URL(fileURLWithPath: home).appendingPathComponent("Caches/covers")
        }
        let caches = FileManager.default.urls(for: .cachesDirectory, in: .userDomainMask).first
            ?? FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent("Library/Caches")
        return caches.appendingPathComponent(Bundle.main.bundleIdentifier ?? "org.macnativegames.launcher")
            .appendingPathComponent("covers")
    }

    /// The downloaded cover of `game`, if there is one (a game without a GameTDB id never has one: Switch 2's).
    func path(_ game: String) -> String? {
        if let seen = known[game] { return seen }
        let found = GameCatalog.gameTDB[game].flatMap(cache.found)?.path
        known[game] = found
        return found
    }

    /// Asks GameTDB for the covers of `games`, in this order, each one only when its cover is not kept already.
    func fetch(_ games: [String]) {
        for game in games where !asked.contains(game) {
            asked.insert(game)
            guard let id = GameCatalog.gameTDB[game], cache.needsFetch(id) else { continue }
            queue.append(game)
        }
        guard !running, !queue.isEmpty else { return }
        running = true
        Task { await drain() }
    }

    private func drain() async {
        let version = Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? "dev"
        while !queue.isEmpty {
            let game = queue.removeFirst()
            guard let id = GameCatalog.gameTDB[game] else { continue }
            let result = await GameTDB.download(id: id, chinese: T.zh, cache: cache) {
                await GameTDB.fetch($0, version: version)
            }
            note(game, id, result)
            if case .found(let file) = result {
                known[game] = file.path
                arrived += 1
            }
        }
        running = false
    }

    private func note(_ game: String, _ id: String, _ result: CoverResult) {
        switch result {
        case .found: CoverFlowTrace.note("cover \(game) \(id): downloaded")
        case .missing: CoverFlowTrace.note("cover \(game) \(id): GameTDB has none")
        case .failed: CoverFlowTrace.note("cover \(game) \(id): download failed, tried again next launch")
        }
    }
}
