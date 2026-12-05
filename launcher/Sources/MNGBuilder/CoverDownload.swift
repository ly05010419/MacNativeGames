import Foundation

/// A case's cover from GameTDB, downloaded on the player's Mac (user 2026-12-02: "用 网上找图的 开源方案" → GameTDB). No
/// game's picture is in the repository nor in the app (tests/test_no_game_art.py): the source holds only GameTDB's ids
/// (GameCatalog.gameTDB), and this file is the one place that names GameTDB's picture server. Only Foundation here, so
/// launcher/tests/test_launcher_gametdb_covers.py builds it alone and runs its rules.
///
/// GameTDB's FAQ lets software use its pictures and asks for a link to it; the home page had one ("封面：GameTDB")
/// until the user took it off (2026-12-04: "都删掉 这个提示"). Politely: one
/// request at a time, each cover fetched once and kept; a cover found is kept 30 days (the server's own max-age), a
/// cover GameTDB has in none of the tried sizes and regions is remembered 30 days, a failed download (no network, a
/// timeout, a login page) is tried again at the next launch only. The Launcher works without a network (CLAUDE.md:
/// "Launcher 装上就能用，不需要联网"): a case without a cover shows its built app's icon, or is plain.
enum GameTDB {
    static let server = "https://art.gametdb.com/switch"
    /// The front of the box: coverM (352 x 570) first, else cover (160 x 260).
    static let types = ["coverM", "cover"]
    /// A cover found, or a cover GameTDB does not have, is asked for again after this long.
    static let keep: TimeInterval = 30 * 24 * 3600
    /// A cover is a JPEG of about 130 KB (coverM): anything bigger is not one.
    static let largest = 4 << 20
    static let timeout: TimeInterval = 15

    /// The regions asked, the player's language first: ZH holds the Chinese boxes (scratchpad gametdb.md).
    static func regions(chinese: Bool) -> [String] { chinese ? ["ZH", "US", "EN", "JA"] : ["US", "EN", "JA", "ZH"] }

    /// Every address tried for `id`, in order: each size, in each region.
    static func urls(id: String, chinese: Bool) -> [URL] {
        guard isID(id) else { return [] }
        return types.flatMap { type in
            regions(chinese: chinese).compactMap { URL(string: "\(server)/\(type)/\($0)/\(id).jpg") }
        }
    }

    /// GameTDB's Switch ids are five capital letters and digits (AXN7A), never a path.
    static func isID(_ id: String) -> Bool {
        id.count == 5 && id.unicodeScalars.allSatisfy { ("A"..."Z").contains($0) || ("0"..."9").contains($0) }
    }

    static func isJPEG(_ data: Data) -> Bool {
        data.count >= 3 && data.count <= largest && data.prefix(3) == Data([0xFF, 0xD8, 0xFF])
    }

    /// What one answer means: 404 is a cover GameTDB does not have; 200 with a JPEG is the cover; anything else (a
    /// server error, a hotel's login page, a body too big) is a failure, tried again at the next launch.
    static func classify(status: Int, body: Data) -> CoverFetch {
        if status == 404 { return .missing }
        return status == 200 && isJPEG(body) ? .picture(body) : .failed
    }

    /// Tries `id`'s addresses one after another until one has the cover; remembers a cover GameTDB has nowhere; writes
    /// nothing when a download fails.
    static func download(id: String, chinese: Bool, cache: CoverCache, now: Date = Date(),
                         fetch: (URL) async -> CoverFetch) async -> CoverResult {
        let urls = urls(id: id, chinese: chinese)
        guard !urls.isEmpty else { return .failed }
        for url in urls {
            switch await fetch(url) {
            case .picture(let data):
                return (try? cache.save(data, id: id)).map(CoverResult.found) ?? .failed
            case .missing:
                continue
            case .failed:
                return .failed
            }
        }
        cache.rememberMissing(id, now: now)
        return .missing
    }

    /// One request to GameTDB: no cookies, no stored responses (the cache folder is the cache), the Launcher's name and
    /// version as its User-Agent and nothing about the player.
    static func fetch(_ url: URL, version: String) async -> CoverFetch {
        var request = URLRequest(url: url, cachePolicy: .reloadIgnoringLocalCacheData, timeoutInterval: timeout)
        request.setValue("MNG-Launcher/\(version)", forHTTPHeaderField: "User-Agent")
        do {
            let (bytes, response) = try await session.bytes(for: request)
            guard let http = response as? HTTPURLResponse else { return .failed }
            guard http.statusCode == 200 else { return classify(status: http.statusCode, body: Data()) }
            guard http.expectedContentLength <= Int64(largest) else { return .failed }
            var body = Data()
            for try await byte in bytes {
                body.append(byte)
                if body.count > largest { return .failed }
            }
            return classify(status: 200, body: body)
        } catch {
            return .failed
        }
    }

    private static let session: URLSession = {
        let config = URLSessionConfiguration.ephemeral
        config.urlCache = nil
        config.httpMaximumConnectionsPerHost = 1
        config.timeoutIntervalForRequest = timeout
        config.timeoutIntervalForResource = timeout * 2
        return URLSession(configuration: config)
    }()
}

/// One answer from GameTDB.
enum CoverFetch {
    case picture(Data)
    case missing
    case failed
}

/// What a download of one game's cover came to.
enum CoverResult {
    case found(URL)
    case missing
    case failed
}

/// The downloaded covers: <id>.jpg, and <id>.missing for a cover GameTDB has nowhere (its time is when it was asked).
struct CoverCache {
    let folder: URL

    func picture(_ id: String) -> URL { folder.appendingPathComponent(id + ".jpg") }
    func missingMark(_ id: String) -> URL { folder.appendingPathComponent(id + ".missing") }

    /// The cover kept for `id`, of any age: an old cover still shows while a new one is asked for.
    func found(_ id: String) -> URL? {
        GameTDB.isID(id) && FileManager.default.fileExists(atPath: picture(id).path) ? picture(id) : nil
    }

    /// Whether to ask GameTDB: no cover younger than 30 days and no "has none" younger than 30 days.
    func needsFetch(_ id: String, now: Date = Date()) -> Bool {
        guard GameTDB.isID(id) else { return false }
        return !(young(picture(id), now: now) || young(missingMark(id), now: now))
    }

    /// The cover written whole (a temporary file renamed over the old one); a "has none" mark removed.
    func save(_ data: Data, id: String) throws -> URL {
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        try data.write(to: picture(id), options: .atomic)
        try? FileManager.default.removeItem(at: missingMark(id))
        return picture(id)
    }

    /// GameTDB has no cover for `id` in any size and region tried: asked again in 30 days.
    func rememberMissing(_ id: String, now: Date = Date()) {
        try? FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        let mark = missingMark(id)
        guard (try? Data().write(to: mark, options: .atomic)) != nil else { return }
        try? FileManager.default.setAttributes([.modificationDate: now], ofItemAtPath: mark.path)
    }

    private func young(_ file: URL, now: Date) -> Bool {
        guard let made = (try? FileManager.default.attributesOfItem(atPath: file.path))?[.modificationDate] as? Date
        else { return false }
        return now.timeIntervalSince(made) < GameTDB.keep
    }
}
