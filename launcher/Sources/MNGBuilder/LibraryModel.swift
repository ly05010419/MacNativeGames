import Foundation

struct SupportEntry: Identifiable {
    let id, english, chinese, version, status: String
    init(_ key: String, _ en: String, _ cn: String, _ v: String, _ cv: String, _ s: String, _ cs: String) {
        id = key
        english = en
        chinese = cn
        version = T.s(v, cv)
        status = T.s(s, cs)
    }
    var name: String { T.s(english, chinese) }
    func matches(_ query: String) -> Bool {
        if query.isEmpty { return true }
        let aliases = ["tk2":"totk2 王泪 NS2", "totk":"王泪 NS1", "bw2":"botw2 野炊 NS2", "botw":"野炊 NS1"]
        let words = [english, chinese, id, aliases[id] ?? "", T.gameName(id), GameCatalog.all.contains(id) ? T.gameConsole(id) : ""]
            .joined(separator: " ").folding(options: [.caseInsensitive, .diacriticInsensitive], locale: .current)
        return query.split(whereSeparator: { $0.isWhitespace }).allSatisfy {
            words.contains(String($0).folding(options: [.caseInsensitive, .diacriticInsensitive], locale: .current))
        }
    }
}

enum ShelfFilter: Int, CaseIterable {
    case all, installed, missing
    var title: String {
        switch self {
        case .all: T.s("All", "全部显示")
        case .installed: T.s("Installed", "已安装")
        case .missing: T.s("Not installed", "未安装")
        }
    }
    func games(_ catalog: [String], installed: Set<String>, matching query: String) -> [String] {
        catalog.filter { key in
            (self == .all || installed.contains(key) == (self == .installed)) &&
            (query.isEmpty || SupportEntry.all.first { $0.id == key }?.matches(query) == true)
        }
    }
}

enum GameRevision {
    static let checkBeforeUpdateKey = "checkBeforeGameUpdate"
    static let repository = "ly05010419/MacNativeGames"
    struct Revision: Decodable {
        let sha: String
        struct Detail: Decodable { let message: String }
        let commit: Detail
        var title: String { String(commit.message.prefix(while: { !$0.isNewline })) }
    }
    struct Comparison: Decodable {
        let status: String
        let total_commits: Int
        let commits: [Revision]
        struct FileChange: Decodable { let filename: String; let previous_filename: String? }
        let files: [FileChange]?

        func summary(for game: String) -> String {
            guard let files else { return "" }
            let folder = ["tk2":"totk2", "bw2":"botw2", "pkp":"pokopia"][game] ?? game
            let paths = files.flatMap { [$0.filename, $0.previous_filename].compactMap { $0 } }
            let direct = paths.filter { $0.hasPrefix("games/\(folder)/") }
            var shared = ["shared/", "tools/", "build_app.py", "update_runtime.py"]
            if ["tk2", "bw2", "botw", "mk8dx"].contains(game) { shared.append("games/totk/") }
            let common = paths.contains { path in shared.contains { path.hasPrefix($0) } }
            var labels: [String] = []
            if !direct.isEmpty {
                labels.append(T.s("Game files", "游戏目录") + " · " +
                    direct.prefix(4).map { String($0.dropFirst("games/\(folder)/".count)) }.joined(separator: ", "))
            }
            if common { labels.append(T.s("Shared code or build tools changed", "共享代码或构建工具有变动")) }
            if labels.isEmpty { labels.append(T.s("No direct game changes found in the returned files.", "返回的文件中未发现此游戏的直接改动。")) }
            if files.count >= 300 { labels.append(T.s("Partial file list", "文件列表可能不完整")) }
            return labels.joined(separator: " · ")
        }
    }
    static func valid(_ s: String) -> Bool {
        (7...40).contains(s.count) && s.allSatisfy { $0.isASCII && $0.isHexDigit }
    }
    static func same(_ a: String, _ b: String) -> Bool {
        valid(a) && valid(b) && (a.hasPrefix(b) || b.hasPrefix(a))
    }
}
